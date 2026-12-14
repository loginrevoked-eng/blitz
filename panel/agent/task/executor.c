#include "task.h"
#include <stdio.h>
#include <string.h>

bool task_executor_init(task_executor_t *exec,
                        const char *registry_url,
                        const char *dbfile,
                        uint64_t sync_interval_ms) {
    if (!exec || !registry_url || !dbfile) {
        return false;
    }

    memset(exec, 0, sizeof(*exec));
    snprintf(exec->registry_url, sizeof(exec->registry_url), "%s", registry_url);
    snprintf(exec->dbfile, sizeof(exec->dbfile), "%s", dbfile);
    exec->sync_interval_ms = sync_interval_ms;

    if (db_open(&exec->db, exec->dbfile) != 0) {
        return false;
    }

    if (!task_store_init(&exec->db)) {
        db_close(&exec->db);
        return false;
    }

    return true;
}

bool task_sync(task_executor_t *exec) {
    if (!exec) {
        return false;
    }

    bool reg_ok  = task_registry_sync(exec);
    bool dl_ok   = task_downloader_fetch_missing(exec);
    bool load_ok = task_loader_load_all(exec);

    exec->last_synced_ms = task_now_ms();
    return reg_ok && dl_ok && load_ok;
}

void task_tick(task_executor_t *exec, uint64_t tick_interval_ms) {
    if (!exec) {
        return;
    }

    uint64_t now_ms = task_now_ms();

    if (exec->sync_interval_ms > 0) {
        uint64_t effective_sync = (exec->sync_interval_ms < tick_interval_ms)
                                      ? tick_interval_ms
                                      : exec->sync_interval_ms;
        if (exec->last_synced_ms == 0 || (now_ms - exec->last_synced_ms) >= effective_sync) {
            task_sync(exec);
        }
    }

    task_call_ready_tasks(exec, tick_interval_ms);
}

void task_executor_destroy(task_executor_t *exec) {
    if (!exec) {
        return;
    }

    task_loader_unload_all(exec);
    exec->task_count = 0;
    db_close(&exec->db);
}
