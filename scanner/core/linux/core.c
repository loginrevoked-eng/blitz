#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

#include "core.h"
#include "script.h"
#include "fs.h"
#include "logger/logger.h"
#include "../module/abi.h"
#include "../module/module.h"
#include "nf.h"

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
        "CORE_ERROR_SCRIPT_MATCH",
        "CORE_ERROR_MODULE_LOAD",
        "CORE_ERROR_MODULE_ACTION"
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
        "script portrule evaluation failed",
        "could not load a native module",
        "could not start a native module action"
    };
    return (unsigned)error < sizeof(messages) / sizeof(messages[0]) ? messages[error] : "unknown core error";
}

static void core_set_error(core_t *c, core_error_t error) {
    if (c) c->last_error = error;
}

int core_stats_summary(core_t *c, char *out, uint32_t cap) {
    if (!c || !c->scanner_initialized || (out == NULL && cap != 0)) return -1;

    char scan_summary[512];
    int scan_len = syn_stats_summary_prose(&c->scanner_handle,
                                            scan_summary, sizeof(scan_summary));
    if (scan_len < 0 || (size_t)scan_len >= sizeof(scan_summary)) return -1;

    return snprintf(out, cap,
        "%s Core actions: started=%llu completed=%llu start_failures=%llu; "
        "peak_active=%u max_active=%u.",
        scan_summary,
        (unsigned long long)c->stats.actions_started,
        (unsigned long long)c->stats.actions_completed,
        (unsigned long long)c->stats.action_start_failures,
        c->stats.peak_active_actions, c->max_coro);
}

static void core_rollback_modules(core_t *c, uint32_t first)
{
    for (uint32_t i = c->module_count; i > first; i--) {
        module_t *module = c->modules[i - 1];
        if (module && !module_unload(module))
            core_logger_error("could not roll back native module: %s",
                              module->path ? module->path : "(unknown)");
        c->modules[i - 1] = NULL;
    }
    c->module_count = first;
}

int core_load_module(core_t *c, char *module_name)
{
    if (!c || !module_name || !*module_name || !c->loop) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    core_logger_debug("loading native module: %s", module_name);
    if (!c->plugin_api) {
        c->plugin_api = calloc(1, sizeof(*c->plugin_api));
        if (!c->plugin_api || !host_plugin_api_init(c->plugin_api, c)) {
            free(c->plugin_api);
            c->plugin_api = NULL;
            core_logger_error("could not initialize native plugin host API");
            core_set_error(c, CORE_ERROR_MODULE_LOAD);
            return 0;
        }
    }

    module_t *module = module_load(module_name, c->plugin_api);
    if (!module) {
        core_logger_error("native module load failed: %s", module_name);
        core_set_error(c, CORE_ERROR_MODULE_LOAD);
        return 0;
    }
    if (c->module_count == c->module_capacity) {
        uint32_t capacity = c->module_capacity ? c->module_capacity * 2 : 4;
        if (capacity < c->module_capacity ||
            (size_t)capacity > SIZE_MAX / sizeof(*c->modules)) {
            module_unload(module);
            core_set_error(c, CORE_ERROR_OUT_OF_MEMORY);
            return 0;
        }
        module_t **modules = realloc(c->modules, (size_t)capacity * sizeof(*modules));
        if (!modules) {
            module_unload(module);
            core_logger_error("out of memory storing native modules");
            core_set_error(c, CORE_ERROR_OUT_OF_MEMORY);
            return 0;
        }
        c->modules = modules;
        c->module_capacity = capacity;
    }
    c->modules[c->module_count++] = module;
    core_logger_debug("native module initialized: %s",
                      module->vtable->name ? module->vtable->name : module_name);
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

int core_load_modules(core_t *c, char **modules, uint32_t len)
{
    if (!c || (len && !modules)) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    uint32_t first = c->module_count;
    for (uint32_t i = 0; i < len; i++) {
        if (!core_load_module(c, modules[i])) {
            core_error_t error = c->last_error;
            core_rollback_modules(c, first);
            core_set_error(c, error);
            return 0;
        }
    }
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

int core_load_modules_dir(core_t *c, const char *modules_dir)
{
    if (!c || !modules_dir || !*modules_dir) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    char **paths = NULL;
    uint32_t count = 0;
    if (!list_dir(modules_dir, "*.so", &paths, &count)) {
        core_logger_error("cannot list native modules in: %s", modules_dir);
        core_set_error(c, CORE_ERROR_MODULE_LOAD);
        return 0;
    }
    if (count == 0) {
        core_logger_error("no native modules found in: %s", modules_dir);
        free(paths);
        core_set_error(c, CORE_ERROR_MODULE_LOAD);
        return 0;
    }
    core_logger_debug("found %u native modules in %s", count, modules_dir);
    int ok = core_load_modules(c, paths, count);
    for (uint32_t i = 0; i < count; i++) free(paths[i]);
    free(paths);
    return ok;
}

/* ---- scheduling ---- */

static void on_script_done(void *ud) {
    core_t *c = ud;
    c->coros--;
    c->stats.actions_completed++;
    uv_async_send(&c->wake);    /* a slot is free */
}

static void on_module_done(void *ud, host_plugin_action_status_t status)
{
    if (status == HOST_PLUGIN_ACTION_CRITICAL_ERROR)
        core_logger_error("native module action reported a critical error");
    else if (status == HOST_PLUGIN_ACTION_ERROR_OCCURRED)
        core_logger_debug("native module action reported an error");
    else if (status == HOST_PLUGIN_ACTION_SUCCESS)
        core_logger_debug("native module action succeeded");
    else
        core_logger_debug("native module action returned unknown status %d", (int)status);
    on_script_done(ud);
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

static void start_module_action(core_t *c, scan_target_t target, module_t *module)
{
    uint32_t ip;
    memcpy(&ip, target.ip, sizeof(ip));
    c->coros++;
    uint32_t active = c->coros;
    module_invoke_result_t result = module_invoke(module, ip,
        (uint16_t)target.port, on_module_done, c);
    if (result == MODULE_INVOKE_NO_MATCH) {
        c->coros--;
        return;
    }
    if (result == MODULE_INVOKE_ERROR) {
        c->coros--;
        c->stats.action_start_failures++;
        core_logger_debug("native module action could not start");
        core_set_error(c, CORE_ERROR_MODULE_ACTION);
        return;
    }

    c->stats.actions_started++;
    if (active > c->stats.peak_active_actions)
        c->stats.peak_active_actions = active;
}

static void pump(uv_async_t *wake) {
    core_t *c = wake->data;

    /* check BEFORE consuming, so a target that arrives last is not missed */
    int scan_done = atomic_load_explicit(&c->wait_done, memory_order_acquire);

    /* fill every free slot, resuming where the last call stopped */
    while (!c->finished && c->coros < c->max_coro) {
        if (!c->target_ready) {
            if (!syn_scan_consume_target(&c->scanner_handle, &c->target)) {
                if (scan_done) c->finished = 1;
                break;
            }
            c->target_ready = 1;
            c->next_script = 0;
            c->next_module = 0;
        }
        if (c->next_script < script_count(c->script)) {
            uint32_t i = c->next_script++;
            if (script_matches(c->script, i, c->target.port))
                start_action(c, c->target, i);
            else if (script_engine_last_error(c->script) != SE_ERROR_NONE)
                core_set_error(c, CORE_ERROR_SCRIPT_MATCH);
        } else if (c->next_module < c->module_count) {
            module_t *module = c->modules[c->next_module++];
            start_module_action(c, c->target, module);
        } else {
            c->target_ready = 0;
        }
    }

    if (c->finished && c->coros == 0) uv_stop(c->loop);
}

static void on_stats_timer(uv_timer_t *timer) {
    core_t *c = timer->data;
    if (atomic_load_explicit(&c->wait_done, memory_order_acquire)) return;

    char scan_stats[512], stats[768];
    int scan_len = syn_scan_format_stats(&c->scanner_handle, scan_stats, sizeof(scan_stats));
    if (scan_len < 0) return;
    uint64_t epps = syn_scan_calculate_epps(&c->scanner_handle);
    int stats_len = snprintf(stats, sizeof(stats),
        "core active=%u/%u peak=%u started=%llu done=%llu start_fail=%llu | %s | epps=%llu",
        c->coros, c->max_coro, c->stats.peak_active_actions,
        (unsigned long long)c->stats.actions_started,
        (unsigned long long)c->stats.actions_completed,
        (unsigned long long)c->stats.action_start_failures, scan_stats,
        (unsigned long long)epps);
    if (stats_len >= 0 && (size_t)stats_len < sizeof(stats)) core_logger_show_stats(stats);
}

/* scanner thread: only wake the consumer, pump takes the target itself */
static void on_open_target(uint32_t addr, uint16_t port, void *userdata) {
    (void)addr;
    (void)port;
    uv_async_send(userdata);
}

/* pthread watcher: wake libuv when scanner shutdown completes. */
static void *scan_wait_worker(void *userdata) {
    core_t *c = userdata;
    c->wait_result = syn_scan_wait(&c->scanner_handle, SYN_SCAN_WAIT_ALL,
                                   UINT32_MAX, UINT32_MAX, UINT32_MAX, 1000);
    atomic_store_explicit(&c->wait_done, 1, memory_order_release);
    uv_async_send(&c->wake);
    return NULL;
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
                      uint32_t pps, uint32_t tick_ms,
                      int stat_dashboard, uint32_t stat_update_interval_ms,
                      uint32_t tx_batch_pkts, int drop_source_port) {
    if (!c) return 0;
    core_set_error(c, CORE_ERROR_NONE);
    if (!cidr || !ports) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    core_logger_debug("initializing scanner: cidr=%s ports=%s pps=%u tick_ms=%u",
                      cidr, ports, pps, tick_ms);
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
    ADD_OPTION(syn_scan_add_pps(&ctx->options, pps));
    ADD_OPTION(syn_scan_add_tick_ms(&ctx->options, tick_ms));
    ADD_OPTION(syn_scan_add_stat_dashboard(&ctx->options, stat_dashboard));
    ADD_OPTION(syn_scan_add_stat_update_interval_ms(&ctx->options, stat_update_interval_ms));
    ADD_OPTION(syn_scan_add_tx_batch_pkts(&ctx->options, tx_batch_pkts));

    ADD_OPTION(syn_scan_add_open_target_callback(&ctx->options, on_open_target, wake));

    if (drop_source_port)
    {
        if (nft_drop_tcp(src_port) != 0)
        {
            core_logger_error("could not install nftables filter for source port %u", src_port);
            core_set_error(c, CORE_ERROR_SCAN_CONFIG);
            return 0;
        }
        c->nft_filter_installed = 1;
        c->nft_filter_port = src_port;
        core_logger_debug("installed nftables source-port filter for %u", src_port);
    }

    core_logger_debug("starting scanner workers");
    result = syn_scan_start(ctx);
    if (result != SYN_SCAN_BUILDER_OK) {
        core_logger_error("scanner start failed (%d)", (int)result);
        core_set_error(c, CORE_ERROR_SCAN_START);
        return 0;
    }
    c->scanner_initialized = 1;
    core_logger_debug("scanner initialized successfully");

    char config[2048];
    if (syn_scan_format_config(ctx, config, sizeof(config)) >= 0)
        core_logger_info("Scan configuration:\n%s", config);
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

#undef ADD_OPTION

/* ---- public API ---- */

int core_init(core_t *c, const char *script_dir,
              uint32_t max_coro, unsigned op_timeout_ms, int sandboxed,
              uint32_t lua_hotloop_threshold) {
    if (!c) return 0;
    core_logger_debug("core initialization started: max_coro=%u timeout_ms=%u sandboxed=%s lua_hotloop_threshold=%u",
                      max_coro, op_timeout_ms, sandboxed ? "true" : "false",
                      lua_hotloop_threshold);
    memset(c, 0, sizeof(*c));
    core_set_error(c, CORE_ERROR_NONE);
    core_logger_enable_ansi();
    c->max_coro = max_coro;

    if (max_coro == 0) {
        core_logger_error("max_coro must be at least 1");
        core_set_error(c, CORE_ERROR_MAX_CORO);
        return 0;
    }
    c->loop = uv_default_loop();
    if (script_dir && script_dir[0] != '\0') {
    size_t script_dir_len = strlen(script_dir);
    c->script_dir = malloc(script_dir_len + 1);
    if (!c->script_dir) {
        core_logger_error("out of memory");
        core_set_error(c, CORE_ERROR_OUT_OF_MEMORY);
        return 0;
    }
    memcpy(c->script_dir, script_dir, script_dir_len + 1);

    c->script = script_engine_new(op_timeout_ms, sandboxed, lua_hotloop_threshold);
    if (!c->script) {
        core_set_error(c, CORE_ERROR_SCRIPT_ENGINE);
        return 0;
    }
    core_logger_debug("LuaJIT script engine initialized");
    script_engine_add_logger_module(c->script, "logger");
    char **script_paths = NULL;
    uint32_t n_scripts = 0;
    size_t path_len = strlen(c->script_dir);
    if (path_len >= 4 && strcmp(c->script_dir + path_len - 4, ".lua") == 0) {
        script_paths = malloc(sizeof(*script_paths));
        if (script_paths) {
            script_paths[0] = malloc(path_len + 1);
            if (script_paths[0]) {
                memcpy(script_paths[0], c->script_dir, path_len + 1);
                n_scripts = 1;
            } else {
                free(script_paths);
                script_paths = NULL;
            }
        }
        if (!script_paths) {
            core_logger_error("out of memory");
            core_set_error(c, CORE_ERROR_OUT_OF_MEMORY);
            return 0;
        }
    } else if (!list_dir(c->script_dir, "*.lua", &script_paths, &n_scripts)) {
        core_logger_error("cannot list Lua scripts in: %s", c->script_dir);
        core_set_error(c, CORE_ERROR_SCRIPT_DIR_READ);
        return 0;
    }
    core_logger_debug("found %u Lua scripts in %s", n_scripts, c->script_dir);
    if (n_scripts == 0) {
        free(script_paths);
        core_logger_error("no Lua scripts found in: %s", c->script_dir);
        core_set_error(c, CORE_ERROR_NO_SCRIPTS);
        return 0;
    }

    int scripts_ok = 1;
    for (uint32_t i = 0; i < n_scripts; i++) {
        core_logger_debug("loading Lua script: %s", script_paths[i]);
        if (!script_load(c->script, script_paths[i])) {
            core_set_error(c, CORE_ERROR_SCRIPT_LOAD);
            scripts_ok = 0;
            break;
        }
    }
    for (uint32_t i = 0; i < n_scripts; i++) free(script_paths[i]);
    free(script_paths);
    if (!scripts_ok) return 0;
    core_logger_debug("loaded %u Lua scripts", n_scripts);
    } else {
        core_logger_debug("Lua scripts disabled: no script path configured");
    }

    c->next_script = 0;
    c->next_module = 0;
    c->target_ready = 0;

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

    core_logger_debug("core initialization completed; libuv handles are ready");
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

static void on_termination_signal(uv_signal_t *watcher, int signum) {
    core_t *c = watcher->data;
    if (c) core_stop_scan(c, (unsigned long)signum);
    if (c && c->sigint_ready) uv_signal_stop(&c->sigint_watcher);
    if (c && c->sigterm_ready) uv_signal_stop(&c->sigterm_watcher);
}

int core_start(core_t *c) {
    if (!c || !c->scan_started || !c->wake_ready || !c->stats_timer_ready) {
        core_set_error(c, CORE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    core_logger_debug("starting core event-loop services");
    core_set_error(c, CORE_ERROR_NONE);
    int rc = uv_signal_init(c->loop, &c->sigint_watcher);
    if (rc != 0) {
        core_logger_error("failed to initialize SIGINT watcher: %s", uv_strerror(rc));
        core_set_error(c, CORE_ERROR_UV_INIT);
        return 0;
    }
    c->sigint_ready = 1;
    c->sigint_watcher.data = c;
    rc = uv_signal_init(c->loop, &c->sigterm_watcher);
    if (rc != 0) {
        core_logger_error("failed to initialize SIGTERM watcher: %s", uv_strerror(rc));
        core_set_error(c, CORE_ERROR_UV_INIT);
        return 0;
    }
    c->sigterm_ready = 1;
    c->sigterm_watcher.data = c;
    rc = uv_signal_start(&c->sigint_watcher, on_termination_signal, SIGINT);
    if (rc == 0) rc = uv_signal_start(&c->sigterm_watcher, on_termination_signal, SIGTERM);
    if (rc != 0) {
        core_logger_error("failed to start termination signal watchers: %s", uv_strerror(rc));
        core_set_error(c, CORE_ERROR_UV_INIT);
        return 0;
    }
    atomic_store_explicit(&c->wait_done, 0, memory_order_relaxed);
    if (pthread_create(&c->wait_thread, NULL, scan_wait_worker, c) != 0) {
        core_logger_error("failed to start the asynchronous scanner wait");
        core_set_error(c, CORE_ERROR_WAIT_START);
        return 0;
    }
    c->wait_started = 1;

    rc = uv_timer_start(&c->stats_timer, on_stats_timer, 250, 250);
    if (rc != 0) {
        core_logger_error("failed to start the stats timer: %s", uv_strerror(rc));
        core_set_error(c, CORE_ERROR_STATS_TIMER_START);
        return 0;
    }
    core_logger_debug("core event-loop services started");
    core_set_error(c, CORE_ERROR_NONE);
    return 1;
}

void core_run(core_t *c) {
    core_logger_debug("entering core event loop");
    uv_run(c->loop, UV_RUN_DEFAULT);
    core_logger_debug("core event loop stopped");
}

void core_stop_scan(core_t *c, unsigned long ctrl_type) {
    syn_scan_stop(&c->scanner_handle, SYN_SCAN_QUIT_CTRL_C,
                  "Console control event %lu", ctrl_type);
}

int core_destroy(core_t *c) {
    if (!c) return 0;
    core_logger_debug("destroying core resources");
    core_error_t last_error = c->last_error;

    int wait_ok = 1;
    int filter_ok = 1;
    if (c->wait_started) {
        if (pthread_join(c->wait_thread, NULL) != 0 || c->wait_result != 0)
            wait_ok = 0;
        if (!wait_ok) core_logger_error("asynchronous scanner wait failed");
        c->wait_started = 0;
    }

    if (c->scan_started) {
        syn_scan_ctx_clear(&c->scanner_handle);
        c->scan_started = 0;
    }
    if (c->nft_filter_installed)
    {
        if (nft_undrop_tcp(c->nft_filter_port) != 0)
        {
            core_logger_error("could not remove nftables source-port filter for %u",
                              c->nft_filter_port);
            filter_ok = 0;
        }
        else
        {
            core_logger_debug("removed nftables source-port filter for %u",
                              c->nft_filter_port);
            c->nft_filter_installed = 0;
            c->nft_filter_port = 0;
        }
    }

    int modules_ok = 1;
    for (uint32_t i = c->module_count; i > 0; i--) {
        if (!module_unload(c->modules[i - 1])) {
            core_logger_error("native module still has active work: %s",
                              c->modules[i - 1]->path);
            modules_ok = 0;
        } else {
            c->modules[i - 1] = NULL;
        }
    }
    if (modules_ok) {
        free(c->modules);
        c->modules = NULL;
        c->module_count = c->module_capacity = 0;
        free(c->plugin_api);
        c->plugin_api = NULL;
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
    if (c->sigint_ready) {
        uv_signal_stop(&c->sigint_watcher);
        uv_close((uv_handle_t *)&c->sigint_watcher, NULL);
        c->sigint_ready = 0;
    }
    if (c->sigterm_ready) {
        uv_signal_stop(&c->sigterm_watcher);
        uv_close((uv_handle_t *)&c->sigterm_watcher, NULL);
        c->sigterm_ready = 0;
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
    if (!modules_ok && last_error == CORE_ERROR_NONE)
        c->last_error = CORE_ERROR_MODULE_ACTION;
    return wait_ok && modules_ok && filter_ok;
}
