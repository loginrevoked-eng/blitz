#ifndef PINGPONG_H
#define PINGPONG_H

#include "gcont.h"
#include "task/task.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
    PP_MAX_ENTRIES     = 16,
    PP_MAX_NAME_LEN    = 64,
    PP_MIN_INTERVAL_MS = 500
};

typedef struct {
    char name[PP_MAX_NAME_LEN];
    gcont_t value;
} node_state_entry_t;

typedef struct {
    uint64_t timestamp;
    size_t entry_count;
    node_state_entry_t entries[PP_MAX_ENTRIES];
} node_state_t;

typedef enum {
    PING_PONG_PING,
    PING_PONG_PONG
} ping_pong_kind_t;

typedef struct {
    ping_pong_kind_t kind;
    node_state_t state;
} ping_pong_t;

typedef gcont_t (*ping_pong_status_cb_t)(void);
typedef void (*ping_pong_tick_cb_t)(const ping_pong_t *msg, uint64_t tick_interval_ms, void *ud);

typedef struct {
    char name[PP_MAX_NAME_LEN];
    ping_pong_status_cb_t cb;
    gcont_kind_t kind;
} ping_pong_status_spec_t;

typedef struct {
    pthread_t thread;
    pthread_mutex_t lock;
    uint64_t interval_ms;
    atomic_bool *interrupted;
    atomic_bool running;
    size_t status_count;
    ping_pong_status_spec_t statuses[PP_MAX_ENTRIES];
    ping_pong_tick_cb_t tick_cb;
    void *tick_cb_ud;
    task_executor_t executor;
    bool executor_initialized;
} ping_pong_worker_t;

/* --- Node State & Message Helpers --- */

void node_state_init(node_state_t *state);
bool node_state_add_entry(node_state_t *state, const char *name, gcont_t value);
ping_pong_t node_state_as_ping(const node_state_t *state);
ping_pong_t node_state_as_pong(const node_state_t *state);
int ping_pong_writef(FILE *stream, const ping_pong_t *msg);
int ping_pong_write_fmt_fileno(int fd, const char *fmt, const ping_pong_t *msg);
int ping_pong_write_json_fileno(int fd, const ping_pong_t *msg);

/* --- Worker & Owned Task Executor Lifecycle --- */

bool ping_pong_worker_init(ping_pong_worker_t *worker, atomic_bool *interrupted);
bool ping_pong_init_executor(ping_pong_worker_t *worker,
                             const char *registry_url,
                             const char *dbfile,
                             uint64_t sync_interval_ms);
void ping_pong_worker_destroy(ping_pong_worker_t *worker);
void ping_pong_worker_set_tick_cb(ping_pong_worker_t *worker,
                                  ping_pong_tick_cb_t cb,
                                  void *ud);
bool ping_pong_worker_add_status(ping_pong_worker_t *worker,
                                 const char *name,
                                 ping_pong_status_cb_t cb,
                                 gcont_kind_t kind);
bool ping_pong_start_worker(ping_pong_worker_t *worker, uint64_t interval_ms);
void ping_pong_stop_worker(ping_pong_worker_t *worker);

#endif /* PINGPONG_H */
