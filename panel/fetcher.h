#ifndef FETCHER_H
#define FETCHER_H

#include "proto_handler.h"
#include "db.h"

/* Seconds a queued DB task may live before it's expired, unless the row's
 * own `age` column gives a (nonzero) override. */
#define MAX_TASK_AGE 300

/* How often fetcher_loop_start()'s background thread polls the `tasks`
 * table for new work. */
#define CACHE_POLL_INTERVAL 5

typedef enum {
    FETCH_OK = 0,
    FETCH_ERR_TOO_MANY_CLIENTS,  /* identity unknown and pending table is full */
    FETCH_ERR_QUEUE_FULL,        /* identity's queue is already at MAX_QUEUE_LEN */
    FETCH_ERR_DB,                /* sqlite prepare/step failed */
} FetchStatus;

const char *fetch_status_str(FetchStatus status);

/* Creates the `tasks` table (id, name, theplugfields, state, createdat,
 * age) that fetcher_poll_once() reads from. Call once at startup. */
int fetcher_create_table(SqliteDB *db);

/*
 * Enqueues a task to be handed out the next time `identity` polls via
 * ph_plug_poll. Creates a pending-queue slot for `identity` if it hasn't
 * been seen before.
 *
 * Takes ownership of `task`'s heap-allocated plugin_arguments pointers
 * (shallow copy into the queue) -- the caller must not free or reuse
 * `task` after a successful call.
 */
FetchStatus fetcher_enqueue_task(ProtoHandler *handler, const char *identity, const PluggableTask *task);

/* Number of tasks currently queued for `identity`, or -1 if unknown. */
int fetcher_pending_count(ProtoHandler *handler, const char *identity);

/*
 * Reads every row in `tasks` with state = 'pending'. A row expires (state
 * set to 'expired') once its age reaches MAX_TASK_AGE, or its own `age`
 * column if that's set and nonzero. Everything else gets decoded and
 * enqueued onto the matching identity's queue; rows that can't be
 * enqueued yet (queue full / too many clients) are left pending to retry
 * on the next call. Dispatched rows are marked state = 'dispatched'.
 */
FetchStatus fetcher_poll_once(ProtoHandler *handler, SqliteDB *db);

/* Background loop: calls fetcher_poll_once() every CACHE_POLL_INTERVAL
 * seconds until fetcher_loop_stop() is called. */
typedef struct {
    ProtoHandler *handler;
    SqliteDB *db;
    pthread_t thread;
    volatile int running;
} FetcherLoop;

void fetcher_loop_start(FetcherLoop *loop, ProtoHandler *handler, SqliteDB *db);
void fetcher_loop_stop(FetcherLoop *loop);

#endif