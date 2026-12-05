#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"            /* pulls in uv.h, synblast/scan.h, windows.h in the right order */
#include "script.h"
#include "fs.h"
#include "logger/logger.h"

static void format_ip(const scan_target_t *t, char out[INET_ADDRSTRLEN]) {
    if (!inet_ntop(AF_INET, t->ip, out, INET_ADDRSTRLEN)) strcpy(out, "?");
}

const char *core_error_name(core_error_t error) {
    static const char *const names[] = {
        "CORE_ERROR_NONE",
        "CORE_ERROR_INVALID_ARGUMENT",
        "CORE_ERROR_OUT_OF_MEMORY",
        "CORE_ERROR_SCRIPT_ENGINE",
        "CORE_ERROR_SCRIPT_LOAD",
        "CORE_ERROR_SCRIPT_DIR_READ",
        "CORE_ERROR_NO_SCRIPTS",
        "CORE_ERROR_MAX_CORO",
        "CORE_ERROR_SCAN_CONFIG",
        "CORE_ERROR_SCAN_START",
        "CORE_ERROR_UV_INIT",
        "CORE_ERROR_WAIT_START",
        "CORE_ERROR_WAIT_REGISTER",
        "CORE_ERROR_STATS_TIMER_START",
        "CORE_ERROR_SCAN_WAIT",
        "CORE_ERROR_SCRIPT_ACTION",
        "CORE_ERROR_SCRIPT_MATCH"
    };
    return (unsigned)error < sizeof(names) / sizeof(names[0]) ? names[error] : "CORE_ERROR_UNKNOWN";
}

const char *core_error_to_string(core_error_t error) {
    static const char *const messages[] = {
        "no error",
        "invalid core argument or state",
        "out of memory",
        "could not initialize the script engine",
        "could not load a script",
        "could not list scripts in the script directory",
        "the script directory contains no Lua scripts",
        "max_coro must be greater than zero",
        "could not configure the scanner",
        "could not start the scanner",
        "could not initialize a libuv handle",
        "could not start the asynchronous scanner wait",
        "could not register the scanner completion callback",
        "could not start the stats timer",
        "the asynchronous scanner wait failed",
        "could not start a script action",
        "script portrule evaluation failed"
    };
    return (unsigned)error < sizeof(messages) / sizeof(messages[0]) ? messages[error] : "unknown core error";
}

static void core_set_error(core_t *c, core_error_t error) {
    if (c) c->last_error = error;
}

/* ---- scheduling ---- */

static void on_script_done(void *ud) {
    core_t *c = ud;
    c->coros--;
    c->stats.actions_completed++;
    uv_async_send(&c->wake);    /* a slot is free */
}

static void start_action(core_t *c, scan_target_t target, uint32_t script) {
    char ip[INET_ADDRSTRLEN];
    format_ip(&target, ip);

    c->coros++;                 /* before starting: it may finish at once */
    uint32_t active = c->coros;
    if (!script_start_action(c->script, script, ip, (uint16_t)target.port,
                             on_script_done, c)) {
        c->coros--;
        c->stats.action_start_failures++;
        core_set_error(c, CORE_ERROR_SCRIPT_ACTION);
    } else {
        c->stats.actions_started++;
        if (active > c->stats.peak_active_actions)
            c->stats.peak_active_actions = active;
    }
}

static void pump(uv_async_t *wake) {
    core_t *c = wake->data;

    /* check BEFORE consuming, so a target that arrives last is not missed */
    int scan_done = WaitForSingleObject(c->wait_thread, 0) != WAIT_TIMEOUT;

    /* fill every free slot, resuming where the last call stopped */
    while (!c->finished && c->coros < c->max_coro) {
        if (c->next_script == script_count(c->script)) {
            if (!syn_scan_consume_target(&c->scanner_handle, &c->target)) {
                if (scan_done) c->finished = 1;
                break;
            }
            c->next_script = 0;
        }
        uint32_t i = c->next_script++;
        if (script_matches(c->script, i, c->target.port))
            start_action(c, c->target, i);
        else if (script_engine_last_error(c->script) != SE_ERROR_NONE)
            core_set_error(c, CORE_ERROR_SCRIPT_MATCH);
    }

    if (c->finished && c->coros == 0) uv_stop(c->loop);
}

static void on_stats_timer(uv_timer_t *timer) {
    core_t *c = timer->data;
    if (WaitForSingleObject(c->wait_thread, 0) != WAIT_TIMEOUT) return;

    char scan_stats[512], stats[768];
    int scan_len = syn_scan_format_stats(&c->scanner_handle, scan_stats, sizeof(scan_stats));
    if (scan_len < 0) return;
    int stats_len = snprintf(stats, sizeof(stats),
        "core active=%u/%u peak=%u started=%llu done=%llu start_fail=%llu | %s",
        c->coros, c->max_coro, c->stats.peak_active_actions,
        (unsigned long long)c->stats.actions_started,
        (unsigned long long)c->stats.actions_completed,
        (unsigned long long)c->stats.action_start_failures, scan_stats);
    if (stats_len >= 0 && (size_t)stats_len < sizeof(stats)) core_logger_show_stats(stats);
}

/* scanner thread: only wake the consumer, pump takes the target itself */
static void on_open_target(uint32_t addr, uint16_t port, void *userdata) {
    (void)addr;
    (void)port;
    uv_async_send(userdata);
}

/* Windows thread pool: the scan has ended */
static VOID CALLBACK on_scan_done(PVOID userdata, BOOLEAN timed_out) {
    (void)timed_out;
    uv_async_send(userdata);
}

/* ---- scanner ---- */

#define ADD_OPTION(call) do { \
    result = (call); \
    if (result != SYN_SCAN_BUILDER_OK) { \
        core_logger_error("option setup failed (%d): %s", (int)result, #call); \
        core_set_error(c, CORE_ERROR_SCAN_CONFIG); \
        return 0; \
    } \
} while (0)

int core_init_scanner(core_t *c,
                      const char *cidr, const char *ports,
                      uint32_t cooldown_ms, unsigned flags, uint16_t src_port,
                      const uint8_t *key, size_t key_len,
                      uint32_t pps, uint32_t tick_ms,
                      int stat_dashboard, uint32_t stat_update_interval_ms,
                      uint32_t tx_batch_pkts) {
    if (!c) return 0;
    core_set_error(c, CORE_ERROR_NONE);
    if (!cidr || !ports) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    syn_scan_ctx_t *ctx = &c->scanner_handle;
    uv_async_t *wake = &c->wake;
    syn_scan_builder_result_t result;

    c->scan_started = 1;        /* even a half-built scan needs syn_scan_ctx_clear */

    ADD_OPTION(syn_scan_options_init(&ctx->options));
    ADD_OPTION(syn_scan_add_cidr(&ctx->options, cidr));
    ADD_OPTION(syn_scan_add_ports(&ctx->options, ports));
    ADD_OPTION(syn_scan_add_cooldown_ms(&ctx->options, cooldown_ms));
    ADD_OPTION(syn_scan_add_flags(&ctx->options, flags));
    ADD_OPTION(syn_scan_add_src_port(&ctx->options, src_port));
    ADD_OPTION(syn_scan_add_key(&ctx->options, key, key_len));
    ADD_OPTION(syn_scan_add_pps(&ctx->options, pps));
    ADD_OPTION(syn_scan_add_tick_ms(&ctx->options, tick_ms));
    ADD_OPTION(syn_scan_add_stat_dashboard(&ctx->options, stat_dashboard));
    ADD_OPTION(syn_scan_add_stat_update_interval_ms(&ctx->options, stat_update_interval_ms));
    ADD_OPTION(syn_scan_add_tx_batch_pkts(&ctx->options, tx_batch_pkts));

    ADD_OPTION(syn_scan_add_open_target_callback(&ctx->options, on_open_target, wake));

    result = syn_scan_start(ctx);
    if (result != SYN_SCAN_BUILDER_OK) {
        core_logger_error("scanner start failed (%d)", (int)result);
        core_set_error(c, CORE_ERROR_SCAN_START);
        return 0;
    }

    char config[2048];
    if (syn_scan_format_config(ctx, config, sizeof(config)) >= 0)
        core_logger_info("Scan configuration:\n%s", config);
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

#undef ADD_OPTION

/* ---- public API ---- */

int core_init(core_t *c, const char *script_dir,
              uint32_t max_coro, unsigned op_timeout_ms) {
    if (!c) return 0;
    memset(c, 0, sizeof(*c));
    core_set_error(c, CORE_ERROR_NONE);
    core_logger_enable_ansi();
    scan_logger_set_off();
    c->max_coro = max_coro;

    if (max_coro == 0) {
        core_logger_error("max_coro must be at least 1");
        core_set_error(c, CORE_ERROR_MAX_CORO);
        return 0;
    }
    if (!script_dir || script_dir[0] == '\0') script_dir = ".";
    size_t script_dir_len = strlen(script_dir);
    c->script_dir = malloc(script_dir_len + 1);
    if (!c->script_dir) {
        core_logger_error("out of memory");
        core_set_error(c, CORE_ERROR_OUT_OF_MEMORY);
        return 0;
    }
    memcpy(c->script_dir, script_dir, script_dir_len + 1);

    c->script = script_engine_new(op_timeout_ms);
    if (!c->script) {
        core_set_error(c, CORE_ERROR_SCRIPT_ENGINE);
        return 0;
    }
    script_engine_add_logger_module(c->script, "logger");
    c->loop = uv_default_loop();

    char **script_paths = NULL;
    uint32_t n_scripts = 0;
    if (!list_dir(c->script_dir, "*.lua", &script_paths, &n_scripts)) {
        core_logger_error("cannot list Lua scripts in: %s", c->script_dir);
        core_set_error(c, CORE_ERROR_SCRIPT_DIR_READ);
        return 0;
    }
    if (n_scripts == 0) {
        free(script_paths);
        core_logger_error("no Lua scripts found in: %s", c->script_dir);
        core_set_error(c, CORE_ERROR_NO_SCRIPTS);
        return 0;
    }

    int scripts_ok = 1;
    for (uint32_t i = 0; i < n_scripts; i++) {
        if (!script_load(c->script, script_paths[i])) {
            core_set_error(c, CORE_ERROR_SCRIPT_LOAD);
            scripts_ok = 0;
            break;
        }
    }
    for (uint32_t i = 0; i < n_scripts; i++) free(script_paths[i]);
    free(script_paths);
    if (!scripts_ok) return 0;

    c->next_script = script_count(c->script);   /* no target yet */

    /* must exist before the scan starts, its callback uses it */
    if (uv_async_init(c->loop, &c->wake, pump) != 0) {
        core_set_error(c, CORE_ERROR_UV_INIT);
        return 0;
    }
    c->wake_ready = 1;
    if (uv_timer_init(c->loop, &c->stats_timer) != 0) {
        core_set_error(c, CORE_ERROR_UV_INIT);
        return 0;
    }
    c->stats_timer_ready = 1;
    c->wake.data = c;
    c->stats_timer.data = c;

    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

int core_start(core_t *c) {
    if (!c || !c->scan_started || !c->wake_ready || !c->stats_timer_ready) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    core_set_error(c, CORE_ERROR_NONE);
    c->wait_thread = syn_scan_wait_async(&c->scanner_handle, SYN_SCAN_WAIT_ALL, INFINITE, INFINITE, INFINITE, 1000);
    if (c->wait_thread == NULL) {
        core_logger_error("failed to start the asynchronous quit wait");
        core_set_error(c, CORE_ERROR_WAIT_START);
        return 0;
    }

    if (!RegisterWaitForSingleObject(&c->wait_registration, c->wait_thread, on_scan_done, &c->wake, INFINITE, WT_EXECUTEONLYONCE)) {
        core_logger_error("failed to watch for the end of the scan");
        core_set_error(c, CORE_ERROR_WAIT_REGISTER);
        return 0;
    }

    int rc = uv_timer_start(&c->stats_timer, on_stats_timer, 250, 250);
    if (rc != 0) {
        core_logger_error("failed to start the stats timer: %s", uv_strerror(rc));
        core_set_error(c, CORE_ERROR_STATS_TIMER_START);
        return 0;
    }
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

void core_run(core_t *c) {
    uv_run(c->loop, UV_RUN_DEFAULT);
}

void core_stop_scan(core_t *c, unsigned long ctrl_type) {
    syn_scan_stop(&c->scanner_handle, SYN_SCAN_QUIT_CTRL_C,
                  "Console control event %lu", ctrl_type);
}

int core_destroy(core_t *c) {
    if (!c) return 0;
    core_error_t last_error = c->last_error;

    if (c->wait_registration != NULL) {
        /* Wait for an active completion callback before closing loop handles. */
        UnregisterWaitEx(c->wait_registration, INVALID_HANDLE_VALUE);
        c->wait_registration = NULL;
    }

    int wait_ok = 1;
    if (c->wait_thread != NULL) {
        DWORD wait_result = 0;
        if (WaitForSingleObject(c->wait_thread, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeThread(c->wait_thread, &wait_result) || wait_result != 0)
            wait_ok = 0;

        char stats[512];
        if (syn_scan_format_stats(&c->scanner_handle, stats, sizeof(stats)) >= 0)
            core_logger_info_m(1, "\n%s", stats);
        if (!wait_ok)
            core_logger_error("asynchronous quit wait failed");

        CloseHandle(c->wait_thread);
        c->wait_thread = NULL;
    }

    if (c->scan_started) {
        syn_scan_ctx_clear(&c->scanner_handle);
        c->scan_started = 0;
    }

    /* the scanner is cleared by now, so nothing can call uv_async_send */
    if (c->wake_ready) {
        uv_close((uv_handle_t *)&c->wake, NULL);
        c->wake_ready = 0;
    }
    if (c->stats_timer_ready) {
        uv_close((uv_handle_t *)&c->stats_timer, NULL);
        c->stats_timer_ready = 0;
    }
    if (c->loop) {
        uv_run(c->loop, UV_RUN_DEFAULT);    /* finish closing handles */
        uv_loop_close(c->loop);
    }
    script_engine_free(c->script);
    c->script = NULL;
    free(c->script_dir);
    c->script_dir = NULL;
    c->last_error = last_error != CORE_ERROR_NONE
        ? last_error
        : (wait_ok ? CORE_ERROR_NONE : CORE_ERROR_SCAN_WAIT);
    return wait_ok;
}
