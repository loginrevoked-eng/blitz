#include "task.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void upsert_runtime_meta(task_executor_t *exec, const libtask_t *item) {
    for (size_t i = 0; i < exec->task_count; i++) {
        if (strncmp(exec->tasks[i].meta.name, item->name, TASK_MAX_LIB_NAME) == 0) {
            uint64_t prev_exec = exec->tasks[i].meta.last_executed;
            exec->tasks[i].meta = *item;
            if (exec->tasks[i].meta.last_executed == 0) {
                exec->tasks[i].meta.last_executed = prev_exec;
            }
            return;
        }
    }

    if (exec->task_count < TASK_MAX_LIBTASKS) {
        task_runtime_t *rt = &exec->tasks[exec->task_count++];
        memset(rt, 0, sizeof(*rt));
        rt->meta = *item;
    }
}

bool task_downloader_fetch_missing(task_executor_t *exec) {
    if (!exec) {
        return false;
    }

    char libdir[TASK_MAX_PATH] = "./tasks_cache";
    task_settings_get_libdir(&exec->db, libdir, sizeof(libdir));
    mkdir(libdir, 0755);

    libtask_t db_tasks[TASK_MAX_LIBTASKS];
    size_t count = task_store_load_all(&exec->db, db_tasks, TASK_MAX_LIBTASKS);

    bool all_ok = true;
    for (size_t i = 0; i < count; i++) {
        char local_path[TASK_MAX_PATH];
        snprintf(local_path, sizeof(local_path), "%s/%s.so", libdir, db_tasks[i].name);

        if (access(local_path, F_OK) != 0) {
            /* TODO: Download db_tasks[i].url -> local_path */
            fprintf(stderr, "[TASK] Missing '%s', download from %s -> %s\n",
                    db_tasks[i].name, db_tasks[i].url, local_path);
            if (access(local_path, F_OK) != 0) {
                all_ok = false;
                continue;
            }
        }

        upsert_runtime_meta(exec, &db_tasks[i]);
    }

    return all_ok;
}
