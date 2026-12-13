#include "fetcher.h"
#include "deser.h"
#include <sqlite3.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

const char *fetch_status_str(FetchStatus status) {
    switch (status) {
        case FETCH_OK: return "ok";
        case FETCH_ERR_TOO_MANY_CLIENTS: return "too many distinct identities pending";
        case FETCH_ERR_QUEUE_FULL: return "identity's task queue is full";
        case FETCH_ERR_DB: return "database query failed";
        default: return "unknown error";
    }
}

int fetcher_create_table(SqliteDB *db) {
    DbField columns[] = {
        {"id", "INTEGER"},
        {"name", "TEXT NOT NULL"},
        {"plugin_name", "TEXT NOT NULL"},
        {"plugin_url", "TEXT NOT NULL"},
        {"plugin_entry", "TEXT NOT NULL"},
        {"plugin_arguments", "TEXT"},  /* JSON array of strings, e.g. ["--verbose","3"] */
        {"state", "TEXT NOT NULL DEFAULT 'pending'"},
        {"createdat", "REAL NOT NULL"},
        {"age", "REAL"},
    };
    return db_create_table(db, "tasks", columns, 9, "id");
}

/* --- pending-queue side (no DB access) ----------------------------------- */

static PendingTasks *find_or_create_pending_locked(ProtoHandler *handler, const char *identity,
                                                     FetchStatus *status) {
    for (int i = 0; i < handler->pending_count; i++) {
        if (strcmp(handler->pending[i].identity, identity) == 0) {
            *status = FETCH_OK;
            return &handler->pending[i];
        }
    }
    if (handler->pending_count >= MAX_PENDING_CLIENTS) {
        *status = FETCH_ERR_TOO_MANY_CLIENTS;
        return NULL;
    }
    PendingTasks *pt = &handler->pending[handler->pending_count++];
    memset(pt, 0, sizeof(*pt));
    snprintf(pt->identity, sizeof(pt->identity), "%s", identity);
    *status = FETCH_OK;
    return pt;
}

#include <stdio.h>   /* snprintf */

/* Joins plugin_arguments into a single comma-separated string for storage,
 * since there's no array column type. Truncates silently if it overflows
 * buf -- fine for a demo, not fine if args can be long/many. */
static void join_args(const PluggableTask *task, char *buf, size_t buf_size) {
    buf[0] = '\0';
    size_t used = 0;
    for (int i = 0; i < task->plugin_arguments_count; i++) {
        int n = snprintf(buf + used, buf_size - used, "%s%s",
                          i ? "," : "", task->plugin_arguments[i]);
        if (n < 0 || (size_t)n >= buf_size - used) break;
        used += (size_t)n;
    }
}

FetchStatus fetcher_enqueue_task(ProtoHandler *handler, const char *identity, const PluggableTask *task) {
    pthread_mutex_lock(&handler->lock);

    FetchStatus status;
    PendingTasks *pt = find_or_create_pending_locked(handler, identity, &status);
    if (!pt) {
        pthread_mutex_unlock(&handler->lock);
        return status;
    }

    if (pt->queue_len >= MAX_QUEUE_LEN) {
        pthread_mutex_unlock(&handler->lock);
        return FETCH_ERR_QUEUE_FULL;
    }

    pt->queue[pt->queue_len++] = *task;
    char args_joined[512];
    join_args(task, args_joined, sizeof args_joined);

    char created_at[32];
    snprintf(created_at, sizeof created_at, "%f", (double)time(NULL));

    DbField row[6];
    int n = 0;
    snprintf(row[n].name, sizeof(row[n].name), "name");
    snprintf(row[n].value, sizeof(row[n].value), "%s", identity);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "plugin_name");
    snprintf(row[n].value, sizeof(row[n].value), "%s", task->plugin_name);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "plugin_url");
    snprintf(row[n].value, sizeof(row[n].value), "%s", task->plugin_url);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "plugin_entry");
    snprintf(row[n].value, sizeof(row[n].value), "%s", task->plugin_entry);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "plugin_arguments");
    snprintf(row[n].value, sizeof(row[n].value), "%s", args_joined);
    n++;
    snprintf(row[n].name, sizeof(row[n].name), "createdat");
    snprintf(row[n].value, sizeof(row[n].value), "%s", created_at);
    n++;

    /* "id" as the conflict key: since we never set id, it should always be
    * treated as a new row rather than overwriting an existing one -- but
    * that depends entirely on how db_upsert_row resolves an absent/zero id.
    * If this still only shows the latest task instead of a growing list,
    * db_upsert_row is matching on something other than what we expect and
    * I need to see its actual implementation. */
    int rc = db_upsert_row(handler->db, "tasks", row, n, "id");
    if (rc != 0) {
        fprintf(stderr, "enqueue: db_upsert_row failed for identity=%s (rc=%d)\n",
                identity, rc);
        /* Demo-level handling: the in-memory queue still got the task
         * (pt->queue_len was already incremented above), so plug_poll
         * will still deliver it over TCP even if this DB write failed.
         * The two stores can now disagree -- that's the cost of bolting
         * persistence onto an existing in-memory-only queue after the
         * fact. */
    }

    pthread_mutex_unlock(&handler->lock);
    return FETCH_OK;
}

int fetcher_pending_count(ProtoHandler *handler, const char *identity) {
    pthread_mutex_lock(&handler->lock);
    int result = -1;
    for (int i = 0; i < handler->pending_count; i++) {
        if (strcmp(handler->pending[i].identity, identity) == 0) {
            result = handler->pending[i].queue_len;
            break;
        }
    }
    pthread_mutex_unlock(&handler->lock);
    return result;
}

/* --- DB side ---------------------------------------------------------- */

/* `plugin_arguments` is stored as a bare JSON array of strings, e.g.
 * ["--verbose","3"]. NULL/empty means zero arguments. */
static int decode_arguments(const char *json_array, PluggableTask *out) {
    out->plugin_arguments_count = 0;
    if (!json_array || !*json_array) return 0;

    /* doc_parse requires a top-level object, so wrap the array to reuse it. */
    char wrapped[2048];
    int wlen = snprintf(wrapped, sizeof(wrapped), "{\"a\":%s}", json_array);
    if (wlen < 0 || (size_t)wlen >= sizeof(wrapped)) return -1;

    Doc doc;
    if (doc_parse(&doc, wrapped) != DESER_OK) return -1;

    int arr_tok = doc_get_field_tok(&doc, 0, "a");
    int n = doc_array_len(&doc, arr_tok);
    if (n < 0) n = 0;
    if (n > 32) n = 32;

    out->plugin_arguments_count = n;
    for (int i = 0; i < n; i++) {
        int item_tok = doc_array_item_tok(&doc, arr_tok, i);
        const jsmntok_t *t = &doc.tokens[item_tok];
        size_t len = (size_t)(t->end - t->start);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, doc.json + t->start, len);
        buf[len] = '\0';
        out->plugin_arguments[i] = strdup(buf);
    }
    return 0;
}

static void mark_state(SqliteDB *db, sqlite3_int64 id, const char *state) {
    sqlite3_stmt *stmt;
    if (sqlite3_prepare_v2(db->conn, "UPDATE tasks SET state = ? WHERE id = ?", -1, &stmt, NULL) != SQLITE_OK) {
        return;
    }
    sqlite3_bind_text(stmt, 1, state, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, id);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

FetchStatus fetcher_poll_once(ProtoHandler *handler, SqliteDB *db) {
    sqlite3_stmt *stmt;
    const char *sql =
        "SELECT id, name, plugin_name, plugin_url, plugin_entry, plugin_arguments, createdat, age "
        "FROM tasks WHERE state = 'pending'";
    if (sqlite3_prepare_v2(db->conn, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return FETCH_ERR_DB;
    }

    double now = (double)time(NULL);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        sqlite3_int64 id = sqlite3_column_int64(stmt, 0);
        const unsigned char *name = sqlite3_column_text(stmt, 1);
        const unsigned char *plugin_name = sqlite3_column_text(stmt, 2);
        const unsigned char *plugin_url = sqlite3_column_text(stmt, 3);
        const unsigned char *plugin_entry = sqlite3_column_text(stmt, 4);
        const unsigned char *plugin_arguments = sqlite3_column_text(stmt, 5);
        double createdat = sqlite3_column_double(stmt, 6);
        double age_override = sqlite3_column_double(stmt, 7); /* 0 if NULL/unset */

        if (!name || !plugin_name || !plugin_url || !plugin_entry) {
            mark_state(db, id, "invalid");
            continue;
        }

        double limit = (age_override > 0) ? age_override : MAX_TASK_AGE;
        if (now - createdat >= limit) {
            mark_state(db, id, "expired");
            continue;
        }

        PluggableTask task;
        memset(&task, 0, sizeof(task));
        snprintf(task.plugin_name, sizeof(task.plugin_name), "%s", plugin_name);
        snprintf(task.plugin_url, sizeof(task.plugin_url), "%s", plugin_url);
        snprintf(task.plugin_entry, sizeof(task.plugin_entry), "%s", plugin_entry);
        if (decode_arguments((const char *)plugin_arguments, &task) < 0) {
            mark_state(db, id, "invalid");
            continue;
        }

        FetchStatus fs = fetcher_enqueue_task(handler, (const char *)name, &task);
        if (fs == FETCH_OK) {
            mark_state(db, id, "dispatched");
        }
        /* FETCH_ERR_QUEUE_FULL / FETCH_ERR_TOO_MANY_CLIENTS: leave state =
         * 'pending' so this row is retried on the next poll. */
    }

    sqlite3_finalize(stmt);
    return FETCH_OK;
}

/* --- background polling loop --------------------------------------------- */

static void *fetcher_thread_main(void *arg) {
    FetcherLoop *loop = arg;
    while (loop->running) {
        fetcher_poll_once(loop->handler, loop->db);
        sleep(CACHE_POLL_INTERVAL);
    }
    return NULL;
}

void fetcher_loop_start(FetcherLoop *loop, ProtoHandler *handler, SqliteDB *db) {
    loop->handler = handler;
    loop->db = db;
    loop->running = 1;
    pthread_create(&loop->thread, NULL, fetcher_thread_main, loop);
}

void fetcher_loop_stop(FetcherLoop *loop) {
    loop->running = 0;
    pthread_join(loop->thread, NULL);
}