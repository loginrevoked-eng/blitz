#include "task.h"

bool task_registry_sync(task_executor_t *exec) {
    if (!exec) {
        return false;
    }

    /* TODO: Fetch JSON manifest from exec->registry_url and parse with jsmn */
    libtask_t remote[TASK_MAX_LIBTASKS];
    size_t remote_count = 0;

    bool all_ok = true;
    for (size_t i = 0; i < remote_count; i++) {
        if (!task_store_upsert(&exec->db, &remote[i])) {
            all_ok = false;
        }
    }

    return all_ok;
}
