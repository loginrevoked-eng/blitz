#ifndef TASK_H
#define TASK_H

#include "db.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    TASK_MAX_LIB_NAME         = 64,
    TASK_MAX_LIB_URL          = 256,
    TASK_MAX_EXPORTED_LIB_SYM = 128,
    TASK_MAX_PATH             = 256,
    TASK_MAX_LIBTASKS         = 20
};

typedef void (*task_fn_t)(void *task);

typedef struct {
    uint64_t last_executed;
    uint64_t interval; /* 0 = one-shot (run once), >0 = repeat interval in ms */
    char name[TASK_MAX_LIB_NAME];
    char url[TASK_MAX_LIB_URL];
    char exported_sym[TASK_MAX_EXPORTED_LIB_SYM];
} libtask_t;

typedef struct {
    libtask_t meta;
    void *dl_handle;
    task_fn_t fn;
    bool loaded;
} task_runtime_t;

typedef struct {
    SqliteDB db;
    char registry_url[TASK_MAX_LIB_URL];
    char dbfile[TASK_MAX_PATH];
    uint64_t sync_interval_ms; /* 0 = disable periodic re-sync, >0 = sync interval in ms */
    uint64_t last_synced_ms;
    size_t task_count;
    task_runtime_t tasks[TASK_MAX_LIBTASKS];
} task_executor_t;

/* Executor lifecycle & scheduling */
bool task_executor_init(task_executor_t *exec,
                        const char *registry_url,
                        const char *dbfile,
                        uint64_t sync_interval_ms);
bool task_sync(task_executor_t *exec);
size_t task_call_ready_tasks(task_executor_t *exec, uint64_t tick_interval_ms);
void task_tick(task_executor_t *exec, uint64_t tick_interval_ms);
void task_executor_destroy(task_executor_t *exec);

/* Sub-module operations */
uint64_t task_now_ms(void);
bool task_store_init(SqliteDB *db);
bool task_store_upsert(SqliteDB *db, const libtask_t *meta);
size_t task_store_load_all(SqliteDB *db, libtask_t *out, size_t max_out);
bool task_settings_get_libdir(SqliteDB *db, char *out_dir, size_t out_size);
bool task_registry_sync(task_executor_t *exec);
bool task_downloader_fetch_missing(task_executor_t *exec);
bool task_loader_load_all(task_executor_t *exec);
void task_loader_unload_all(task_executor_t *exec);

#endif /* TASK_H */
