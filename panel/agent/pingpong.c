#include "pingpong.h"
#include <inttypes.h>
#include <string.h>
#include <threads.h>
#include <time.h>

typedef struct {
    pthread_t thread;
    bool spawned;
    ping_pong_status_spec_t spec;
    gcont_t result;
} pp_status_job_t;

static uint64_t get_epoch_now(void) {
    time_t now = time(NULL);
    return (now < 0) ? 0 : (uint64_t)now;
}

static void sleep_ms(uint64_t ms) {
    struct timespec ts = {
        .tv_sec  = (time_t)(ms / 1000),
        .tv_nsec = (long)((ms % 1000) * 1000000L)
    };
    thrd_sleep(&ts, NULL);
}

void node_state_init(node_state_t *state) {
    if (!state) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->timestamp = get_epoch_now();
}

bool node_state_add_entry(node_state_t *state, const char *name, gcont_t value) {
    if (!state || !name || state->entry_count >= PP_MAX_ENTRIES) {
        return false;
    }

    node_state_entry_t *entry = &state->entries[state->entry_count++];
    snprintf(entry->name, sizeof(entry->name), "%s", name);
    entry->value = value;

    return true;
}

ping_pong_t node_state_as_ping(const node_state_t *state) {
    ping_pong_t msg = { .kind = PING_PONG_PING };
    if (state) {
        msg.state = *state;
    } else {
        node_state_init(&msg.state);
    }
    return msg;
}

ping_pong_t node_state_as_pong(const node_state_t *state) {
    ping_pong_t msg = { .kind = PING_PONG_PONG };
    if (state) {
        msg.state = *state;
    } else {
        node_state_init(&msg.state);
    }
    return msg;
}

int ping_pong_writef(FILE *stream, const ping_pong_t *msg) {
    if (!stream || !msg) {
        return -1;
    }

    int total = 0;
    int n = fprintf(stream, "[%s] timestamp=%" PRIu64 " entries=%zu\n",
                    msg->kind == PING_PONG_PING ? "PING" : "PONG",
                    msg->state.timestamp,
                    msg->state.entry_count);
    if (n < 0) return -1;
    total += n;

    for (size_t i = 0; i < msg->state.entry_count; i++) {
        const node_state_entry_t *e = &msg->state.entries[i];

        n = fprintf(stream, "  - %s (%s): ", e->name, gcont_kind_name(e->value.kind));
        if (n < 0) return -1;
        total += n;

        n = gcont_fprint(stream, &e->value);
        if (n < 0) return -1;
        total += n;

        n = fprintf(stream, "\n");
        if (n < 0) return -1;
        total += n;
    }

    return total;
}

bool ping_pong_worker_init(ping_pong_worker_t *worker, atomic_bool *interrupted) {
    if (!worker || !interrupted) {
        return false;
    }
    memset(worker, 0, sizeof(*worker));
    if (pthread_mutex_init(&worker->lock, NULL) != 0) {
        return false;
    }
    worker->interrupted = interrupted;
    atomic_init(&worker->running, false);
    worker->executor_initialized = false;
    return true;
}

bool ping_pong_init_executor(ping_pong_worker_t *worker,
                             const char *registry_url,
                             const char *dbfile,
                             uint64_t sync_interval_ms) {
    if (!worker || atomic_load(&worker->running)) {
        return false;
    }

    pthread_mutex_lock(&worker->lock);

    if (worker->executor_initialized) {
        task_executor_destroy(&worker->executor);
        worker->executor_initialized = false;
    }

    bool ok = task_executor_init(&worker->executor, registry_url, dbfile, sync_interval_ms);
    worker->executor_initialized = ok;

    pthread_mutex_unlock(&worker->lock);
    return ok;
}

void ping_pong_worker_destroy(ping_pong_worker_t *worker) {
    if (!worker) {
        return;
    }

    if (worker->executor_initialized) {
        task_executor_destroy(&worker->executor);
        worker->executor_initialized = false;
    }

    pthread_mutex_destroy(&worker->lock);
}

void ping_pong_worker_set_tick_cb(ping_pong_worker_t *worker,
                                  ping_pong_tick_cb_t cb,
                                  void *ud) {
    if (!worker) {
        return;
    }
    pthread_mutex_lock(&worker->lock);
    worker->tick_cb = cb;
    worker->tick_cb_ud = ud;
    pthread_mutex_unlock(&worker->lock);
}

bool ping_pong_worker_add_status(ping_pong_worker_t *worker,
                                 const char *name,
                                 ping_pong_status_cb_t cb,
                                 gcont_kind_t kind) {
    if (!worker || !name || !cb) {
        return false;
    }

    pthread_mutex_lock(&worker->lock);

    if (worker->status_count >= PP_MAX_ENTRIES) {
        pthread_mutex_unlock(&worker->lock);
        return false;
    }

    ping_pong_status_spec_t *spec = &worker->statuses[worker->status_count++];
    snprintf(spec->name, sizeof(spec->name), "%s", name);
    spec->cb = cb;
    spec->kind = kind;

    pthread_mutex_unlock(&worker->lock);
    return true;
}

static void *ping_pong_status_job_thread(void *arg) {
    pp_status_job_t *job = (pp_status_job_t *)arg;
    gcont_t val = job->spec.cb();
    val.kind = job->spec.kind;
    job->result = val;
    return NULL;
}

static void *ping_pong_thread(void *arg) {
    ping_pong_worker_t *worker = (ping_pong_worker_t *)arg;
    uint64_t wait_ms = (worker->interval_ms > PP_MIN_INTERVAL_MS)
                           ? worker->interval_ms
                           : PP_MIN_INTERVAL_MS;

    while (!atomic_load(worker->interrupted)) {
        if (worker->executor_initialized) {
            task_tick(&worker->executor, wait_ms);
        }

        pp_status_job_t jobs[PP_MAX_ENTRIES];
        memset(jobs, 0, sizeof(jobs));

        pthread_mutex_lock(&worker->lock);
        size_t count = worker->status_count;
        for (size_t i = 0; i < count; i++) {
            jobs[i].spec = worker->statuses[i];
        }
        ping_pong_tick_cb_t tick_cb = worker->tick_cb;
        void *tick_ud = worker->tick_cb_ud;
        pthread_mutex_unlock(&worker->lock);

        if (tick_cb) {
            for (size_t i = 0; i < count; i++) {
                if (pthread_create(&jobs[i].thread, NULL, ping_pong_status_job_thread, &jobs[i]) == 0) {
                    jobs[i].spawned = true;
                } else {
                    gcont_t val = jobs[i].spec.cb();
                    val.kind = jobs[i].spec.kind;
                    jobs[i].result = val;
                }
            }

            for (size_t i = 0; i < count; i++) {
                if (jobs[i].spawned) {
                    pthread_join(jobs[i].thread, NULL);
                }
            }

            node_state_t state;
            node_state_init(&state);

            for (size_t i = 0; i < count; i++) {
                node_state_add_entry(&state, jobs[i].spec.name, jobs[i].result);
            }

            ping_pong_t ping = node_state_as_ping(&state);
            tick_cb(&ping, wait_ms, tick_ud);
        }

        sleep_ms(wait_ms);
    }

    atomic_store(&worker->running, false);
    return NULL;
}

bool ping_pong_start_worker(ping_pong_worker_t *worker, uint64_t interval_ms) {
    if (!worker || !worker->interrupted || atomic_load(&worker->running)) {
        return false;
    }

    worker->interval_ms = interval_ms;
    atomic_store(&worker->running, true);

    if (pthread_create(&worker->thread, NULL, ping_pong_thread, worker) != 0) {
        atomic_store(&worker->running, false);
        return false;
    }

    return true;
}

void ping_pong_stop_worker(ping_pong_worker_t *worker) {
    if (!worker || !atomic_load(&worker->running)) {
        return;
    }

    if (worker->interrupted) {
        atomic_store(worker->interrupted, true);
    }
    pthread_join(worker->thread, NULL);
    atomic_store(&worker->running, false);
}

static int write_gcont_fd(int fd, const gcont_t *g) {
    switch (g->kind) {
        case GCONT_U32:   return dprintf(fd, "%" PRIu32, g->u32);
        case GCONT_U64:   return dprintf(fd, "%" PRIu64, g->u64);
        case GCONT_LL:    return dprintf(fd, "%lld", g->ll);
        case GCONT_L:     return dprintf(fd, "%ld", g->l);
        case GCONT_U8:    return dprintf(fd, "%" PRIu8, g->u8);
        case GCONT_PCHAR: return dprintf(fd, "%s", g->pchar ? g->pchar : "(null)");
        case GCONT_CHAR:  return dprintf(fd, "%c", g->c);
        case GCONT_PVOID: return dprintf(fd, "%p", g->pvoid);
        default:          return dprintf(fd, "<invalid>");
    }
}

static int write_entries_fd(int fd, const ping_pong_t *msg) {
    int total = 0;
    for (size_t i = 0; i < msg->state.entry_count; i++) {
        const node_state_entry_t *e = &msg->state.entries[i];

        int n = dprintf(fd, "  - %s (%s): ", e->name, gcont_kind_name(e->value.kind));
        if (n < 0) return -1;
        total += n;

        n = write_gcont_fd(fd, &e->value);
        if (n < 0) return -1;
        total += n;

        n = dprintf(fd, "\n");
        if (n < 0) return -1;
        total += n;
    }
    return total;
}

static int write_json_escaped_str_fd(int fd, const char *s) {
    int total = 0;
    if (write(fd, "\"", 1) != 1) return -1;
    total += 1;

    if (s) {
        for (const char *p = s; *p != '\0'; p++) {
            int n = 0;
            switch (*p) {
                case '"':  n = (write(fd, "\\\"", 2) == 2) ? 2 : -1; break;
                case '\\': n = (write(fd, "\\\\", 2) == 2) ? 2 : -1; break;
                case '\n': n = (write(fd, "\\n", 2) == 2) ? 2 : -1; break;
                case '\r': n = (write(fd, "\\r", 2) == 2) ? 2 : -1; break;
                case '\t': n = (write(fd, "\\t", 2) == 2) ? 2 : -1; break;
                default:   n = (write(fd, p, 1) == 1) ? 1 : -1; break;
            }
            if (n < 0) return -1;
            total += n;
        }
    }

    if (write(fd, "\"", 1) != 1) return -1;
    return total + 1;
}

int ping_pong_write_fmt_fileno(int fd, const char *fmt, const ping_pong_t *msg) {
    if (fd < 0 || !msg) {
        return -1;
    }

    if (!fmt) {
        fmt = "[%k] timestamp=%t entries=%c\n%e";
    }

    int total = 0;
    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            if (write(fd, p, 1) != 1) return -1;
            total += 1;
            continue;
        }

        p++;
        if (*p == '\0') break;

        int n = 0;
        switch (*p) {
            case 'k':
                n = dprintf(fd, "%s", msg->kind == PING_PONG_PING ? "PING" : "PONG");
                break;
            case 't':
                n = dprintf(fd, "%" PRIu64, msg->state.timestamp);
                break;
            case 'c':
                n = dprintf(fd, "%zu", msg->state.entry_count);
                break;
            case 'e':
                n = write_entries_fd(fd, msg);
                break;
            case '%':
                n = (write(fd, "%", 1) == 1) ? 1 : -1;
                break;
            default:
                n = dprintf(fd, "%%%c", *p);
                break;
        }

        if (n < 0) return -1;
        total += n;
    }

    return total;
}

int ping_pong_write_json_fileno(int fd, const ping_pong_t *msg) {
    if (fd < 0 || !msg) {
        return -1;
    }

    int total = 0;
    int n = dprintf(fd, "{\"kind\":\"%s\",\"timestamp\":%" PRIu64 ",\"entries\":{",
                    msg->kind == PING_PONG_PING ? "PING" : "PONG",
                    msg->state.timestamp);
    if (n < 0) return -1;
    total += n;

    for (size_t i = 0; i < msg->state.entry_count; i++) {
        const node_state_entry_t *e = &msg->state.entries[i];

        if (i > 0) {
            if (write(fd, ",", 1) != 1) return -1;
            total += 1;
        }

        n = write_json_escaped_str_fd(fd, e->name);
        if (n < 0) return -1;
        total += n;

        if (write(fd, ":", 1) != 1) return -1;
        total += 1;

        switch (e->value.kind) {
            case GCONT_U32:   n = dprintf(fd, "%" PRIu32, e->value.u32); break;
            case GCONT_U64:   n = dprintf(fd, "%" PRIu64, e->value.u64); break;
            case GCONT_LL:    n = dprintf(fd, "%lld", e->value.ll); break;
            case GCONT_L:     n = dprintf(fd, "%ld", e->value.l); break;
            case GCONT_U8:    n = dprintf(fd, "%" PRIu8, e->value.u8); break;
            case GCONT_PCHAR: n = write_json_escaped_str_fd(fd, e->value.pchar); break;
            case GCONT_CHAR: {
                char tmp[2] = { e->value.c, '\0' };
                n = write_json_escaped_str_fd(fd, tmp);
                break;
            }
            case GCONT_PVOID: {
                char ptr_buf[32];
                snprintf(ptr_buf, sizeof(ptr_buf), "%p", e->value.pvoid);
                n = write_json_escaped_str_fd(fd, ptr_buf);
                break;
            }
            default:
                n = dprintf(fd, "null");
                break;
        }

        if (n < 0) return -1;
        total += n;
    }

    n = dprintf(fd, "}}\n");
    if (n < 0) return -1;
    return total + n;
}
