#include "luatcp.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>
#include <lauxlib.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

#define MT_NAME          "uv.tcp"
#define INITIAL_BUF_CAP  4096
#define READ_CHUNK_SIZE  65536
#define MAX_READ_N       (16u * 1024u * 1024u)

enum { RM_ANY, RM_EXACT, RM_ALL };
enum { OP_NONE, OP_CONNECT, OP_READ, OP_WRITE, OP_TLS, OP_GATHER };
enum { OP_SLEEP = OP_GATHER + 1 };

typedef struct sock sock_t;
typedef struct run run_t;
typedef struct task task_t;
typedef struct task_group task_group_t;

/* one per coroutine started by luatcp_start */
struct run {
    lua_State *main_L;
    lua_State *co;
    uv_timer_t timer;       /* timeout of the single pending operation */
    unsigned timeout_ms;
    int op;                 /* what the coroutine is waiting on */
    sock_t *op_sock;
    sock_t *socks;          /* open sockets created by this coroutine */
    luatcp_done_cb done;
    void *ud;
    task_t *task;
    run_t *spawn_parent;
    task_group_t *group;
    unsigned child_count;
    int finishing;
    int finish_status;
    int finish_nres;
};

struct task {
    lua_State *main_L;
    lua_State *co;
    run_t *run;
    task_group_t *group;
    int thread_ref;
    int status;
    int nres;
    int done;
    int handle_alive;
    int gathered;
    int registered;
    int callback_active;
};

struct task_group {
    run_t *parent;
    task_t **tasks;
    size_t count;
    size_t pending;
};

typedef struct { task_t *task; } task_handle_t;

struct sock {
    uv_tcp_t tcp;
    uv_connect_t creq;
    lua_State *main_L;
    int self_ref;           /* keeps the userdata alive until on_close */
    int closing;
    int connected;
    SSL *ssl;
    BIO *tls_rbio;
    BIO *tls_wbio;
    int tls_handshaking;
    int tls_net_pending;
    int tls_write_ready;
    int tls_reading;
    char *tls_write_data;
    size_t tls_write_len;
    run_t *cn, *rd, *wr;    /* waiters */
    run_t *owner;
    sock_t *next;
    int mode;
    size_t want;
    char *buf;
    size_t len, cap;
};

typedef struct {
    uv_write_t req;
    sock_t *s;
    char data[];
} write_t;

typedef struct {
    uv_write_t req;
    sock_t *s;
    char data[];
} tls_write_t;

static SSL_CTX *tls_ctx;

static char RUNS_KEY;       /* registry[&RUNS_KEY][thread] = run_t* */
static char TASKS_KEY;      /* registry[&TASKS_KEY][thread] = task_t* */
#define TASK_MT_NAME "uv.tcp.task"

static int stack_index(lua_State *L, int index)
{
    return index > 0 || index <= LUA_REGISTRYINDEX ? index : lua_gettop(L) + index + 1;
}

static void registry_get(lua_State *L, const void *key)
{
    lua_pushlightuserdata(L, (void *)key);
    lua_rawget(L, LUA_REGISTRYINDEX);
}

static void registry_set(lua_State *L, const void *key)
{
    lua_pushlightuserdata(L, (void *)key);
    lua_insert(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
}

const char *luatcp_error_to_string(luatcp_error_t err) {
    switch (err) {
    case LUATCP_OK:                   return "success";
    case LUATCP_ERR_UV:               return "libuv error";
    case LUATCP_ERR_EOF:              return "end of file";
    case LUATCP_ERR_CLOSED:           return "closed";
    case LUATCP_ERR_INVALID_ADDRESS:  return "invalid ip address";
    case LUATCP_ERR_NOMEM:            return "out of memory";
    case LUATCP_ERR_NOT_IN_COROUTINE: return "only allowed inside action";
    case LUATCP_ERR_BUSY:             return "another coroutine is already waiting on this operation";
    case LUATCP_ERR_TIMEOUT:          return "timeout";
    case LUATCP_ERR_TOO_BIG:          return "response too large";
    }
    return "unknown error";
}

const char *luatcp_error_name(luatcp_error_t err) {
    switch (err) {
    case LUATCP_OK:                   return "OK";
    case LUATCP_ERR_UV:               return "UV";
    case LUATCP_ERR_EOF:              return "EOF";
    case LUATCP_ERR_CLOSED:           return "CLOSED";
    case LUATCP_ERR_INVALID_ADDRESS:  return "INVALID_ADDRESS";
    case LUATCP_ERR_NOMEM:            return "NOMEM";
    case LUATCP_ERR_NOT_IN_COROUTINE: return "NOT_IN_COROUTINE";
    case LUATCP_ERR_BUSY:             return "BUSY";
    case LUATCP_ERR_TIMEOUT:          return "TIMEOUT";
    case LUATCP_ERR_TOO_BIG:          return "TOO_BIG";
    }
    return "UNKNOWN";
}

static int push_error(lua_State *L, luatcp_error_t err) {
    lua_pushnil(L);
    lua_pushstring(L, luatcp_error_to_string(err));
    lua_pushstring(L, luatcp_error_name(err));
    return 3;
}

static int push_uv_error(lua_State *L, int code) {
    if (code == UV_EOF) return push_error(L, LUATCP_ERR_EOF);
    lua_pushnil(L);
    lua_pushstring(L, uv_strerror(code));
    lua_pushstring(L, uv_err_name(code));
    return 3;
}

/* ---- coroutine lifecycle ---- */

static run_t *find_run(lua_State *L) {
    registry_get(L, &RUNS_KEY);
    lua_pushthread(L);
    lua_rawget(L, -2);
    run_t *r = lua_touserdata(L, -1);
    lua_pop(L, 2);
    return r;
}

static task_t *find_task(lua_State *L, lua_State *co) {
    registry_get(L, &TASKS_KEY);
    lua_pushthread(co);
    lua_xmove(co, L, 1);
    lua_rawget(L, -2);
    task_t *task = lua_touserdata(L, -1);
    lua_pop(L, 2);
    return task;
}

static void sock_close(sock_t *s);
static void tls_drive(sock_t *s);
static void op_end(run_t *r);
static void resume(run_t *r, int nargs);
static void resume_from(run_t *r, lua_State *from, int nargs);
static void run_finish(run_t *r, int status, int nres);
static void run_finalize(run_t *r, int status, int nres);
static void task_maybe_free(task_t *task);
static void task_group_child_done(task_t *task);

static void tls_fail(sock_t *s, const char *message)
{
    run_t *r = s->tls_handshaking ? s->cn : (s->rd ? s->rd : s->wr);
    if (r) {
        int op = r->op;
        op_end(r);
        sock_close(s);
        lua_pushnil(r->co);
        lua_pushstring(r->co, message);
        lua_pushliteral(r->co, "TLS");
        resume(r, 3);
        (void)op;
    } else {
        sock_close(s);
    }
}

static void tls_write_done(uv_write_t *req, int status)
{
    tls_write_t *w = (tls_write_t *)req;
    sock_t *s = w->s;
    free(w);
    s->tls_net_pending = 0;
    if (status < 0) { tls_fail(s, uv_strerror(status)); return; }
    tls_drive(s);
}

static int tls_flush(sock_t *s)
{
    if (s->tls_net_pending || !s->tls_wbio || BIO_ctrl_pending(s->tls_wbio) == 0)
        return 0;
    size_t pending = (size_t)BIO_ctrl_pending(s->tls_wbio);
    if (pending > 65536) pending = 65536;
    tls_write_t *w = malloc(sizeof(*w) + pending);
    if (!w) return UV_ENOMEM;
    int n = BIO_read(s->tls_wbio, w->data, (int)pending);
    if (n <= 0) { free(w); return UV_EPROTO; }
    w->s = s;
    uv_buf_t b = uv_buf_init(w->data, (unsigned)n);
    s->tls_net_pending = 1;
    int rc = uv_write(&w->req, (uv_stream_t *)&s->tcp, &b, 1, tls_write_done);
    if (rc < 0) { s->tls_net_pending = 0; free(w); return rc; }
    return 0;
}

static void tls_finish_write_if_ready(sock_t *s)
{
    if (!s->tls_write_ready || s->tls_net_pending || BIO_ctrl_pending(s->tls_wbio)) return;
    run_t *r = s->wr;
    s->tls_write_ready = 0;
    free(s->tls_write_data);
    s->tls_write_data = NULL;
    s->tls_write_len = 0;
    if (!r) return;
    op_end(r);
    lua_pushboolean(r->co, 1);
    resume(r, 1);
}

static void tls_drive(sock_t *s)
{
    if (s->closing || !s->ssl) return;
    if (s->tls_write_ready && !s->tls_net_pending && !BIO_ctrl_pending(s->tls_wbio)) {
        tls_finish_write_if_ready(s);
        return;
    }
    if (s->tls_handshaking) {
        int rc = SSL_do_handshake(s->ssl);
        if (tls_flush(s) < 0) { tls_fail(s, "TLS transport write failed"); return; }
        if (rc == 1) {
            if (s->tls_net_pending || BIO_ctrl_pending(s->tls_wbio)) return;
            s->tls_handshaking = 0;
            uv_read_stop((uv_stream_t *)&s->tcp);
            s->tls_reading = 0;
            run_t *r = s->cn;
            if (r) { op_end(r); lua_rawgeti(r->co, LUA_REGISTRYINDEX, s->self_ref); resume(r, 1); }
            return;
        }
        int e = SSL_get_error(s->ssl, rc);
        if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return;
        tls_fail(s, "TLS handshake failed");
        return;
    }

    if (s->tls_write_data && s->wr) {
        size_t written = 0;
        int rc = SSL_write_ex(s->ssl, s->tls_write_data, s->tls_write_len, &written);
        if (tls_flush(s) < 0) { tls_fail(s, "TLS transport write failed"); return; }
        if (rc == 1) {
            free(s->tls_write_data);
            s->tls_write_data = NULL;
            s->tls_write_len = 0;
            s->tls_write_ready = 1;
            tls_finish_write_if_ready(s);
        } else {
            int e = SSL_get_error(s->ssl, rc);
            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE)
                tls_fail(s, "TLS write failed");
        }
        return;
    }

    if (s->rd) {
        for (;;) {
            char plain[READ_CHUNK_SIZE];
            size_t got = 0;
            size_t plain_cap = sizeof plain;
            if (s->mode == RM_EXACT && s->want > s->len && s->want - s->len < plain_cap)
                plain_cap = s->want - s->len;
            int rc = SSL_read_ex(s->ssl, plain, plain_cap, &got);
            if (rc == 1 && got) {
                if (s->len + got > MAX_READ_N) { tls_fail(s, "TLS response too large"); return; }
                if (s->len + got > s->cap) {
                    size_t cap = s->cap ? s->cap : INITIAL_BUF_CAP;
                    while (cap < s->len + got) cap *= 2;
                    char *p = realloc(s->buf, cap);
                    if (!p) { tls_fail(s, "out of memory"); return; }
                    s->buf = p; s->cap = cap;
                }
                memcpy(s->buf + s->len, plain, got); s->len += got;
                if (s->mode == RM_ANY || (s->mode == RM_EXACT && s->len >= s->want)) {
                    run_t *r=s->rd; uv_read_stop((uv_stream_t *)&s->tcp); op_end(r);
                    lua_pushlstring(r->co,s->buf,s->len); s->len=0; resume(r,1); return;
                }
                continue;
            }
            int e = SSL_get_error(s->ssl, rc);
            if (e == SSL_ERROR_ZERO_RETURN) {
                if (s->mode == RM_ALL || s->len) {
                    run_t *r=s->rd; uv_read_stop((uv_stream_t *)&s->tcp); op_end(r);
                    lua_pushlstring(r->co,s->buf ? s->buf : "",s->len); s->len=0; resume(r,1);
                } else tls_fail(s, "TLS peer closed");
                return;
            }
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) {
                if (tls_flush(s) < 0) tls_fail(s, "TLS transport write failed");
                return;
            }
            tls_fail(s, "TLS read failed"); return;
        }
    }
}

static void on_run_closed(uv_handle_t *h) {
    free(h->data);
}

static void run_unregister(run_t *r) {
    lua_State *L = r->main_L;
    registry_get(L, &RUNS_KEY);
    lua_pushthread(r->co);
    lua_xmove(r->co, L, 1);
    lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

static void task_unregister(task_t *task) {
    if (!task->registered) return;
    lua_State *L = task->main_L;
    registry_get(L, &TASKS_KEY);
    lua_pushthread(task->co);
    lua_xmove(task->co, L, 1);
    lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    task->registered = 0;
}

static void task_maybe_free(task_t *task) {
    if (!task || !task->done || task->handle_alive || task->callback_active) return;
    task_unregister(task);
    if (task->thread_ref != LUA_NOREF)
        luaL_unref(task->main_L, LUA_REGISTRYINDEX, task->thread_ref);
    free(task);
}

static void push_task_results(lua_State *L, task_t **tasks, size_t count) {
    lua_createtable(L, (int)count, 0);
    int results = stack_index(L, -1);
    for (size_t i = 0; i < count; i++) {
        task_t *task = tasks[i];
        lua_createtable(L, 0, 2);
        int item = stack_index(L, -1);
        lua_pushboolean(L, task->status == LUA_OK);
        lua_setfield(L, item, "ok");
        if (task->status == LUA_OK) {
            lua_createtable(L, task->nres, 0);
            int values = stack_index(L, -1);
            if (task->nres > 0) {
                lua_xmove(task->co, L, task->nres);
                for (int j = task->nres; j > 0; j--)
                    lua_rawseti(L, values, j);
            }
            lua_setfield(L, item, "values");
        } else if (task->nres > 0) {
            lua_pushvalue(task->co, -1);
            lua_xmove(task->co, L, 1);
            lua_setfield(L, item, "error");
        }
        lua_rawseti(L, results, (int)i + 1);
        task->gathered = 1;
        task_unregister(task);
        if (task->thread_ref != LUA_NOREF) {
            luaL_unref(task->main_L, LUA_REGISTRYINDEX, task->thread_ref);
            task->thread_ref = LUA_NOREF;
        }
        task->co = NULL;
        task_maybe_free(task);
    }
}

static void task_group_child_done(task_t *task) {
    task_group_t *group = task->group;
    if (!group) return;
    task->group = NULL;
    if (--group->pending != 0) return;

    run_t *parent = group->parent;
    parent->group = NULL;
    parent->op = OP_NONE;
    push_task_results(parent->co, group->tasks, group->count);
    free(group->tasks);
    free(group);
    resume(parent, 1);
}

static void run_finalize(run_t *r, int status, int nres) {
    task_t *task = r->task;
    run_t *parent = r->spawn_parent;
    if (task) {
        task->run = NULL;
        task->done = 1;
        task->status = status;
        task->nres = nres;
        task->callback_active = 1;
    } else if (r->done) {
        r->done(r->co, status, nres, r->ud);
    }

    run_unregister(r);
    uv_close((uv_handle_t *)&r->timer, on_run_closed);

    if (parent) {
        if (parent->child_count) parent->child_count--;
        if (parent->finishing && parent->child_count == 0)
            run_finalize(parent, parent->finish_status, parent->finish_nres);
    }
    if (task) {
        task_group_child_done(task);
        task->callback_active = 0;
        task_maybe_free(task);
    }
}

static void run_finish(run_t *r, int status, int nres) {
    while (r->socks) sock_close(r->socks);
    if (r->child_count != 0) {
        r->finishing = 1;
        r->finish_status = status;
        r->finish_nres = nres;
        return;
    }
    run_finalize(r, status, nres);
}

static void on_cooperative_resume(uv_timer_t *timer) {
    run_t *r = timer->data;
    if (r->op == OP_NONE) resume(r, 0);
}

static void resume_from(run_t *r, lua_State *from, int nargs) {
    (void)from;
    int st = lua_resume(r->co, nargs);
    int nres = lua_gettop(r->co);
    if (st == LUA_YIELD) {
        if (r->op != OP_NONE) return;           /* waiting for I/O */
        /* Support ordinary coroutine.yield() as a cooperative scheduler tick. */
        uv_timer_start(&r->timer, on_cooperative_resume, 0, 0);
        return;
    }
    run_finish(r, st, nres);
}

static void resume(run_t *r, int nargs) {
    resume_from(r, r->main_L, nargs);
}

/* clears the pending operation; the caller pushes results and resumes */
static void op_end(run_t *r) {
    sock_t *s = r->op_sock;
    if (r->op == OP_CONNECT || r->op == OP_TLS) s->cn = NULL;
    if (r->op == OP_READ)    s->rd = NULL;
    if (r->op == OP_WRITE)   s->wr = NULL;
    r->op = OP_NONE;
    r->op_sock = NULL;
    uv_timer_stop(&r->timer);
}

static void on_timeout(uv_timer_t *t) {
    run_t *r = t->data;
    sock_t *s = r->op_sock;
    int op = r->op;
    op_end(r);

    int n = push_error(r->co, LUATCP_ERR_TIMEOUT);
    if (op == OP_READ) {
        /* the socket stays usable; hand back whatever already arrived */
        uv_read_stop((uv_stream_t *)&s->tcp);
        if (s->ssl) s->tls_reading = 0;
        lua_pushlstring(r->co, s->len ? s->buf : "", s->len);
        s->len = 0;
        n++;
    } else {
        sock_close(s);      /* a half-done connect or write is unusable */
    }
    resume(r, n);
}

static void on_deferred_tls_read(uv_timer_t *timer) {
    run_t *r = timer->data;
    if (r->op != OP_READ || !r->op_sock) return;

    sock_t *s = r->op_sock;
    if (s->closing || s->rd != r || !s->ssl) return;

    uv_timer_start(&r->timer, on_timeout, r->timeout_ms, 0);
    tls_drive(s);
}

static int op_wait(lua_State *L, run_t *r, sock_t *s, int op) {
    r->op = op;
    r->op_sock = s;
    if (op == OP_CONNECT || op == OP_TLS) s->cn = r;
    if (op == OP_READ)    s->rd = r;
    if (op == OP_WRITE)   s->wr = r;
    uv_timer_start(&r->timer, on_timeout, r->timeout_ms, 0);
    return lua_yield(L, 0);
}

static run_t *check_run(lua_State *L, const char *what) {
    run_t *r = find_run(L);
    if (!r || !lua_isyieldable(L))
        luaL_error(L, "%s: %s", what, luatcp_error_to_string(LUATCP_ERR_NOT_IN_COROUTINE));
    return r;
}

static void on_sleep(uv_timer_t *timer) {
    run_t *r = timer->data;
    if (r->op != OP_SLEEP) return;
    r->op = OP_NONE;
    lua_pushboolean(r->co, 1);
    resume(r, 1);
}

/* sleep(ms): suspends only the calling coroutine; not limited by timeout_ms */
static int l_sleep(lua_State *L) {
    lua_Number ms = luaL_checknumber(L, 1);
    luaL_argcheck(L, ms >= 0 && ms <= 4294967295.0, 1, "sleep time out of range");
    run_t *r = check_run(L, "sleep");
    uv_update_time(uv_default_loop());      /* count from now, not from the last loop tick */
    int rc = uv_timer_start(&r->timer, on_sleep, (uint64_t)ms, 0);
    if (rc < 0) return push_uv_error(L, rc);
    r->op = OP_SLEEP;
    return lua_yield(L, 0);
}

luatcp_error_t luatcp_start(lua_State *L, int nargs, unsigned timeout_ms,
                            luatcp_done_cb done, void *ud) {
    run_t *r = calloc(1, sizeof *r);
    if (!r || !lua_checkstack(L, 4)) {
        free(r);
        lua_pop(L, nargs + 1);
        return LUATCP_ERR_NOMEM;
    }
    if (uv_timer_init(uv_default_loop(), &r->timer) < 0) {
        free(r);
        lua_pop(L, nargs + 1);
        return LUATCP_ERR_UV;
    }
    r->timer.data = r;
    r->main_L = L;
    r->timeout_ms = timeout_ms;
    r->done = done;
    r->ud = ud;

    r->co = lua_newthread(L);
    registry_get(L, &RUNS_KEY);
    lua_pushvalue(L, -2);
    lua_pushlightuserdata(L, r);
    lua_rawset(L, -3);
    lua_pop(L, 2);                  /* the table and the thread */

    lua_xmove(L, r->co, nargs + 1);
    resume(r, nargs);
    return LUATCP_OK;
}

static int l_task_gc(lua_State *L) {
    task_handle_t *handle = luaL_checkudata(L, 1, TASK_MT_NAME);
    task_t *task = handle->task;
    handle->task = NULL;
    if (task) {
        task->handle_alive = 0;
        task_maybe_free(task);
    }
    return 0;
}

static int l_spawn(lua_State *L) {
    run_t *parent = check_run(L, "spawn");
    luaL_checktype(L, 1, LUA_TTHREAD);
    lua_State *co = lua_tothread(L, 1);
    luaL_argcheck(L, co && co != L && lua_status(co) == LUA_OK &&
                  lua_gettop(co) == 1 && lua_isfunction(co, 1),
                  1, "expected a new coroutine created with coroutine.create");
    luaL_argcheck(L, !find_task(L, co), 1, "coroutine was already spawned");

    task_handle_t *handle = lua_newuserdata(L, sizeof(*handle));
    handle->task = NULL;
    luaL_getmetatable(L, TASK_MT_NAME);
    lua_setmetatable(L, -2);

    task_t *task = calloc(1, sizeof(*task));
    run_t *r = calloc(1, sizeof(*r));
    if (!task || !r) {
        free(task);
        free(r);
        return push_error(L, LUATCP_ERR_NOMEM);
    }
    task->main_L = parent->main_L;
    task->co = co;
    task->run = r;
    task->thread_ref = LUA_NOREF;
    task->handle_alive = 1;
    r->main_L = parent->main_L;
    r->co = co;
    r->timeout_ms = parent->timeout_ms;
    r->task = task;
    r->spawn_parent = parent;

    if (uv_timer_init(uv_default_loop(), &r->timer) < 0) {
        free(task);
        free(r);
        return push_error(L, LUATCP_ERR_UV);
    }
    r->timer.data = r;

    lua_pushvalue(L, 1);
    lua_xmove(L, task->main_L, 1);
    task->thread_ref = luaL_ref(task->main_L, LUA_REGISTRYINDEX);
    registry_get(task->main_L, &TASKS_KEY);
    lua_pushvalue(L, 1);
    lua_xmove(L, task->main_L, 1);
    lua_pushlightuserdata(task->main_L, task);
    lua_rawset(task->main_L, -3);
    lua_pop(task->main_L, 1);
    task->registered = 1;
    registry_get(task->main_L, &RUNS_KEY);
    lua_pushvalue(L, 1);
    lua_xmove(L, task->main_L, 1);
    lua_pushlightuserdata(task->main_L, r);
    lua_rawset(task->main_L, -3);
    lua_pop(task->main_L, 1);

    handle->task = task;
    parent->child_count++;
    resume_from(r, L, 0);
    return 1;
}

static int l_gather(lua_State *L) {
    run_t *parent = check_run(L, "gather");
    luaL_checktype(L, 1, LUA_TTABLE);
    size_t count = lua_objlen(L, 1);
    task_t **tasks = count ? calloc(count, sizeof(*tasks)) : NULL;
    if (count && !tasks) return push_error(L, LUATCP_ERR_NOMEM);

    size_t pending = 0;
    for (size_t i = 0; i < count; i++) {
        lua_rawgeti(L, 1, (lua_Integer)i + 1);
        task_handle_t *handle = luaL_checkudata(L, -1, TASK_MT_NAME);
        task_t *task = handle->task;
        lua_pop(L, 1);
        luaL_argcheck(L, task && !task->gathered && !task->group,
                      1, "task is invalid or has already been gathered");
        for (size_t j = 0; j < i; j++)
            luaL_argcheck(L, tasks[j] != task, 1, "duplicate task in gather list");
        tasks[i] = task;
        if (!task->done) pending++;
    }

    if (pending == 0) {
        push_task_results(L, tasks, count);
        free(tasks);
        return 1;
    }

    task_group_t *group = calloc(1, sizeof(*group));
    if (!group) {
        free(tasks);
        return push_error(L, LUATCP_ERR_NOMEM);
    }
    group->parent = parent;
    group->tasks = tasks;
    group->count = count;
    group->pending = pending;
    parent->group = group;
    parent->op = OP_GATHER;
    for (size_t i = 0; i < count; i++) {
        if (!tasks[i]->done) tasks[i]->group = group;
    }
    return lua_yield(L, 0);
}

/* ---- sockets ---- */

static void on_close(uv_handle_t *h) {
    sock_t *s = h->data;
    run_t *waiting[3] = { s->cn, s->rd, s->wr };

    for (int i = 0; i < 3; i++) {
        run_t *r = waiting[i];
        if (!r) continue;
        op_end(r);
        resume(r, push_error(r->co, LUATCP_ERR_CLOSED));
    }

    free(s->buf);
    free(s->tls_write_data);
    if (s->ssl) SSL_free(s->ssl);
    s->ssl = NULL; s->tls_rbio = s->tls_wbio = NULL;
    s->buf = NULL;
    s->len = s->cap = 0;
    luaL_unref(s->main_L, LUA_REGISTRYINDEX, s->self_ref);
}

static void sock_close(sock_t *s) {
    if (s->closing) return;
    s->closing = 1;

    if (s->owner) {
        sock_t **p = &s->owner->socks;
        while (*p && *p != s) p = &(*p)->next;
        if (*p) *p = s->next;
        s->owner = NULL;
    }
    uv_close((uv_handle_t *)&s->tcp, on_close);
}

static void on_connect(uv_connect_t *req, int st) {
    sock_t *s = req->data;
    run_t *r = s->cn;
    if (!r) return;                 /* timed out */
    op_end(r);

    if (st < 0) {
        sock_close(s);
        resume(r, push_uv_error(r->co, st));
        return;
    }
    s->connected = 1;
    lua_rawgeti(r->co, LUA_REGISTRYINDEX, s->self_ref);
    resume(r, 1);
}

static int l_connect(lua_State *L) {
    const char *ip = luaL_checkstring(L, 1);
    lua_Integer port = luaL_checkinteger(L, 2);
    luaL_argcheck(L, port >= 0 && port <= 65535, 2, "port out of range");
    run_t *r = check_run(L, "connect");

    struct sockaddr_storage addr;
    memset(&addr, 0, sizeof addr);
    if (uv_ip4_addr(ip, (int)port, (struct sockaddr_in *)&addr) != 0 &&
        uv_ip6_addr(ip, (int)port, (struct sockaddr_in6 *)&addr) != 0)
        return push_error(L, LUATCP_ERR_INVALID_ADDRESS);

    sock_t *s = lua_newuserdata(L, sizeof *s);
    memset(s, 0, sizeof *s);
    s->main_L = r->main_L;
    luaL_getmetatable(L, MT_NAME);
    lua_setmetatable(L, -2);

    int rc = uv_tcp_init(uv_default_loop(), &s->tcp);
    if (rc < 0) return push_uv_error(L, rc);
    s->tcp.data = s;
    s->creq.data = s;

    lua_pushvalue(L, -1);
    s->self_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    s->owner = r;
    s->next = r->socks;
    r->socks = s;

    rc = uv_tcp_connect(&s->creq, &s->tcp, (const struct sockaddr *)&addr, on_connect);
    if (rc < 0) {
        sock_close(s);
        return push_uv_error(L, rc);
    }
    return op_wait(L, r, s, OP_CONNECT);
}

static void on_write(uv_write_t *req, int st) {
    write_t *w = (write_t *)req;
    sock_t *s = w->s;
    run_t *r = s->wr;
    free(w);
    if (!r || s->closing) return;   /* on_close wakes the waiter */
    op_end(r);

    if (st < 0) {
        resume(r, push_uv_error(r->co, st));
    } else {
        lua_pushboolean(r->co, 1);
        resume(r, 1);
    }
}

static int l_write(lua_State *L) {
    sock_t *s = luaL_checkudata(L, 1, MT_NAME);
    size_t len;
    const char *data = luaL_checklstring(L, 2, &len);

    if (s->closing || !s->connected) return push_error(L, LUATCP_ERR_CLOSED);
    if (len == 0) { lua_pushboolean(L, 1); return 1; }
    run_t *r = check_run(L, "write");
    if (s->wr) return push_error(L, LUATCP_ERR_BUSY);

    if (s->ssl) {
        s->tls_write_data = malloc(len);
        if (!s->tls_write_data) return push_error(L, LUATCP_ERR_NOMEM);
        memcpy(s->tls_write_data, data, len);
        s->tls_write_len = len;
        r->op = OP_WRITE; r->op_sock = s; s->wr = r;
        uv_timer_start(&r->timer, on_timeout, r->timeout_ms, 0);
        tls_drive(s);
        return lua_yield(L, 0);
    }

    write_t *w = malloc(sizeof *w + len);
    if (!w) return push_error(L, LUATCP_ERR_NOMEM);
    memcpy(w->data, data, len);
    w->s = s;

    uv_buf_t b = uv_buf_init(w->data, (unsigned int)len);
    int rc = uv_write(&w->req, (uv_stream_t *)&s->tcp, &b, 1, on_write);
    if (rc < 0) {
        free(w);
        return push_uv_error(L, rc);
    }
    return op_wait(L, r, s, OP_WRITE);
}

static void on_alloc(uv_handle_t *h, size_t suggested, uv_buf_t *b) {
    sock_t *s = h->data;
    (void)suggested;
    size_t chunk = READ_CHUNK_SIZE;
    if (s->mode == RM_EXACT && s->want - s->len < chunk) chunk = s->want - s->len;

    if (s->len + chunk > s->cap) {
        size_t cap = s->cap ? s->cap : INITIAL_BUF_CAP;
        while (cap < s->len + chunk) cap *= 2;
        char *nb = realloc(s->buf, cap);
        if (!nb) { *b = uv_buf_init(NULL, 0); return; }
        s->buf = nb;
        s->cap = cap;
    }
    *b = uv_buf_init(s->buf + s->len, (unsigned int)chunk);
}

static void on_tls_alloc(uv_handle_t *h, size_t suggested, uv_buf_t *b) {
    (void)h; (void)suggested;
    char *p = malloc(READ_CHUNK_SIZE);
    *b = uv_buf_init(p, p ? READ_CHUNK_SIZE : 0);
}

static void deliver(sock_t *s) {
    run_t *r = s->rd;
    uv_read_stop((uv_stream_t *)&s->tcp);
    op_end(r);
    lua_pushlstring(r->co, s->len ? s->buf : "", s->len);
    s->len = 0;
    resume(r, 1);
}

static void on_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *b) {
    sock_t *s = stream->data;
    if (s->ssl) {
        if (nread > 0) {
            if (BIO_write(s->tls_rbio, b->base, (int)nread) != nread) { free(b->base); tls_fail(s, "TLS input buffer failed"); return; }
            free(b->base);
            tls_drive(s);
        } else {
            free(b->base);
            if (nread < 0) tls_fail(s, nread == UV_EOF ? "TLS transport closed" : uv_strerror((int)nread));
        }
        return;
    }
    (void)b;
    if (nread == 0 || !s->rd) return;

    if (nread > 0) {
        s->len += (size_t)nread;
        if (s->mode == RM_ANY || (s->mode == RM_EXACT && s->len >= s->want)) {
            deliver(s);
            return;
        }
        if (s->len < MAX_READ_N) return;
    } else if (nread == UV_EOF && (s->mode == RM_ALL || s->len > 0)) {
        deliver(s);
        return;
    }

    run_t *r = s->rd;
    uv_read_stop(stream);
    op_end(r);
    s->len = 0;
    resume(r, nread > 0 ? push_error(r->co, LUATCP_ERR_TOO_BIG)
                        : push_uv_error(r->co, (int)nread));
}

static int l_read(lua_State *L) {
    sock_t *s = luaL_checkudata(L, 1, MT_NAME);
    int mode = RM_ANY;
    size_t want = 0;

    if (lua_type(L, 2) == LUA_TNUMBER) {
        lua_Integer n = luaL_checkinteger(L, 2);
        luaL_argcheck(L, n > 0 && (uint64_t)n <= MAX_READ_N, 2, "read size out of range");
        mode = RM_EXACT;
        want = (size_t)n;
    } else if (lua_type(L, 2) == LUA_TSTRING) {
        luaL_argcheck(L, strcmp(lua_tostring(L, 2), "a") == 0, 2,
                      "expected a byte count or \"a\"");
        mode = RM_ALL;
    } else {
        luaL_argcheck(L, lua_isnoneornil(L, 2), 2, "expected a byte count or \"a\"");
    }

    if (s->closing || !s->connected) return push_error(L, LUATCP_ERR_CLOSED);
    run_t *r = check_run(L, "read");
    if (s->rd) return push_error(L, LUATCP_ERR_BUSY);

    s->mode = mode;
    s->want = want;
    s->len = 0;

    if (!s->tls_reading) {
        int rc = uv_read_start((uv_stream_t *)&s->tcp, s->ssl ? on_tls_alloc : on_alloc, on_read);
        if (rc < 0) return push_uv_error(L, rc);
        if (s->ssl) s->tls_reading = 1;
    }
    if (s->ssl) {
        r->op = OP_READ; r->op_sock = s; s->rd = r;
        int rc = uv_timer_start(&r->timer, on_deferred_tls_read, 0, 0);
        if (rc < 0) {
            op_end(r);
            uv_read_stop((uv_stream_t *)&s->tcp);
            s->tls_reading = 0;
            return push_uv_error(L, rc);
        }
        return lua_yield(L, 0);
    }
    return op_wait(L, r, s, OP_READ);
}

static int l_start_tls(lua_State *L)
{
    sock_t *s = luaL_checkudata(L, 1, MT_NAME);
    const char *hostname = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    int verify = lua_toboolean(L, 3);
    if (s->closing || !s->connected) return push_error(L, LUATCP_ERR_CLOSED);
    if (s->ssl) return push_error(L, LUATCP_ERR_BUSY);
    run_t *r = check_run(L, "start_tls");
    if (s->cn || s->rd || s->wr) return push_error(L, LUATCP_ERR_BUSY);
    s->ssl = SSL_new(tls_ctx);
    if (!s->ssl) return push_error(L, LUATCP_ERR_NOMEM);
    s->tls_rbio = BIO_new(BIO_s_mem());
    s->tls_wbio = BIO_new(BIO_s_mem());
    if (!s->tls_rbio || !s->tls_wbio) {
        BIO_free(s->tls_rbio); BIO_free(s->tls_wbio);
        s->tls_rbio = s->tls_wbio = NULL;
        sock_close(s); return push_error(L, LUATCP_ERR_NOMEM);
    }
    BIO_set_mem_eof_return(s->tls_rbio, -1);
    SSL_set_bio(s->ssl, s->tls_rbio, s->tls_wbio);
    SSL_set_connect_state(s->ssl);
    SSL_set_verify(s->ssl, verify ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);
    if (SSL_set_tlsext_host_name(s->ssl, hostname) != 1 ||
        (verify && SSL_set1_host(s->ssl, hostname) != 1)) {
        sock_close(s); return push_error(L, LUATCP_ERR_UV);
    }
    s->tls_handshaking = 1;
    int rc = uv_read_start((uv_stream_t *)&s->tcp, on_tls_alloc, on_read);
    if (rc < 0) { sock_close(s); return push_uv_error(L, rc); }
    r->op = OP_TLS; r->op_sock = s; s->cn = r;
    uv_timer_start(&r->timer, on_timeout, r->timeout_ms, 0);
    tls_drive(s);
    return lua_yield(L, 0);
}

/* does not yield, so it is also safe from <close> variables */
static int l_close(lua_State *L) {
    sock_close(luaL_checkudata(L, 1, MT_NAME));
    return 0;
}

static const luaL_Reg tcp_methods[] = {
    {"read",    l_read},
    {"write",   l_write},
    {"close",   l_close},
    {"start_tls", l_start_tls},
    {"__close", l_close},
    {NULL, NULL}
};

void luatcp_add_module(lua_State *L, const char *name)
{
    if (!tls_ctx) {
        OPENSSL_init_ssl(0, NULL);
        tls_ctx = SSL_CTX_new(TLS_client_method());
        if (tls_ctx) {
            (void)SSL_CTX_set_default_verify_paths(tls_ctx);
        }
        if (!tls_ctx) luaL_error(L, "cannot initialize TLS trust store");
    }
    #ifdef SIGPIPE
        signal(SIGPIPE, SIG_IGN);
    #endif
    lua_newtable(L);
    registry_set(L, &RUNS_KEY);
    lua_newtable(L);
    registry_set(L, &TASKS_KEY);

    luaL_newmetatable(L, TASK_MT_NAME);
    lua_pushcfunction(L, l_task_gc);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);

    luaL_newmetatable(L, MT_NAME);
    luaL_register(L, NULL, tcp_methods);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    lua_newtable(L);
    lua_pushcfunction(L, l_connect);
    lua_setfield(L, -2, "connect");
    lua_pushcfunction(L, l_spawn);
    lua_setfield(L, -2, "spawn");
    lua_pushcfunction(L, l_gather);
    lua_setfield(L, -2, "gather");
    lua_pushcfunction(L, l_sleep);
    lua_setfield(L, -2, "sleep");
    lua_setglobal(L, name);
}