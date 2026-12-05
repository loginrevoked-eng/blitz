#ifndef CORE_H
#define CORE_H

#include <stddef.h>
#include <stdint.h>
#include <uv.h>              /* must come before anything that includes windows.h */

#include "synblast/scan.h"
#include <windows.h>

#include "script.h"

typedef enum {
    CORE_ERROR_NONE = 0,
    CORE_ERROR_INVALID_ARGUMENT,
    CORE_ERROR_OUT_OF_MEMORY,
    CORE_ERROR_SCRIPT_ENGINE,
    CORE_ERROR_SCRIPT_LOAD,
    CORE_ERROR_SCRIPT_DIR_READ,
    CORE_ERROR_NO_SCRIPTS,
    CORE_ERROR_MAX_CORO,
    CORE_ERROR_SCAN_CONFIG,
    CORE_ERROR_SCAN_START,
    CORE_ERROR_UV_INIT,
    CORE_ERROR_WAIT_START,
    CORE_ERROR_WAIT_REGISTER,
    CORE_ERROR_STATS_TIMER_START,
    CORE_ERROR_SCAN_WAIT,
    CORE_ERROR_SCRIPT_ACTION,
    CORE_ERROR_SCRIPT_MATCH
} core_error_t;

const char *core_error_name(core_error_t error);
const char *core_error_to_string(core_error_t error);

typedef struct core_stats {
    uint32_t peak_active_actions;
    uint64_t actions_started;
    uint64_t actions_completed;
    uint64_t action_start_failures;
} core_stats_t;

typedef struct {
    script_engine_t *script;
    char *script_dir;
    core_stats_t stats;
    core_error_t last_error;    /* most recent core failure; NONE means success */
    uv_loop_t *loop;
    uv_async_t wake;            /* runs pump */
    uv_timer_t stats_timer;
    int wake_ready;
    int stats_timer_ready;
    HANDLE wait_registration;
    syn_scan_ctx_t scanner_handle;
    int scan_started;           /* scanner_handle needs syn_scan_ctx_clear */
    HANDLE wait_thread;

    scan_target_t target;       /* target being worked through */
    uint32_t next_script;       /* == script_count means get a new target */

    uint32_t coros, max_coro;
    int finished;

} core_t;

/* Loads every *.lua file found in script_dir and sets up the loop handles.
 * Does not start the scan.
 * Safe to core_destroy after failure. Returns 1 on success, 0 on failure. */
int core_init(core_t *c, const char *script_dir,
              uint32_t max_coro, unsigned op_timeout_ms);

/* Configures and starts the scan. The open-target callback is wired by core.
 * Call after core_init succeeded. Safe to core_destroy after failure.
 * Returns 1 on success, 0 on failure. */
int core_init_scanner(core_t *c,
                      const char *cidr, const char *ports,
                      uint32_t cooldown_ms, unsigned flags, uint16_t src_port,
                      const uint8_t *key, size_t key_len,
                      uint32_t pps, uint32_t tick_ms,
                      int stat_dashboard, uint32_t stat_update_interval_ms,
                      uint32_t tx_batch_pkts);

/* Starts the scan-end watcher and the stats timer.
 * Call after core_init_scanner (and after the console handler is registered). */
int core_start(core_t *c);

/* Runs the event loop until everything is done. */
void core_run(core_t *c);

/* Asks the scan to stop. Safe to call from the console handler thread. */
void core_stop_scan(core_t *c, unsigned long ctrl_type);

/* Reaps the scanner, closes loop handles, and releases core resources.
 * Returns 1 if the scanner wait finished cleanly, 0 otherwise. */
int core_destroy(core_t *c);

#endif /* CORE_H */
