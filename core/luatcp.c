#include "luatcp.h"
#include <stdlib.h>
#include <string.h>
#include <uv.h>
#include "lua/include/lauxlib.h"

#define MT_NAME          "uv.tcp"
#define INITIAL_BUF_CAP  4096
#define READ_CHUNK_SIZE  65536
#define MAX_READ_N       (16u * 1024u * 1024u)

enum { RM_ANY, RM_EXACT, RM_ALL };
enum { OP_NONE, OP_CONNECT, OP_READ, OP_WRITE };

typedef struct sock sock_t;

/* one per coroutine started by luatcp_start */
typedef struct {
    lua_State *main_L;
    lua_State *co;
    uv_timer_t timer;       /* timeout of the single pending operation */
    unsigned timeout_ms;
    int op;                 /* what the coroutine is waiting on */
    sock_t *op_sock;
    sock_t *socks;          /* open sockets created by this coroutine */
    luatcp_done_cb done;
    void *ud;
} run_t;

struct sock {
    uv_tcp_t tcp;
    uv_connect_t creq;
    lua_State *main_L;
    int self_ref;           /* keeps the userdata alive until on_close */
    int closing;
    int connected;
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

static char RUNS_KEY;       /* registry[&RUNS_KEY][thread] = run_t* */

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
    lua_rawgetp(L, LUA_REGISTRYINDEX, &RUNS_KEY);
    lua_pushthread(L);
    lua_rawget(L, -2);
    run_t *r = lua_touserdata(L, -1);
    lua_pop(L, 2);
    return r;
}

static void sock_close(sock_t *s);

static void on_run_closed(uv_handle_t *h) {
    free(h->data);
}

static void run_finish(run_t *r, int status, int nres) {
    while (r->socks) sock_close(r->socks);
    r->done(r->co, status, nres, r->ud);

    /* drop the anchor; co may be collected from here on */
    lua_State *L = r->main_L;
    lua_rawgetp(L, LUA_REGISTRYINDEX, &RUNS_KEY);
    lua_pushthread(r->co);
    lua_xmove(r->co, L, 1);
    lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);

    uv_close((uv_handle_t *)&r->timer, on_run_closed);
}

static void resume(run_t *r, int nargs) {
    int nres = 0;
    int st = lua_resume(r->co, r->main_L, nargs, &nres);
    if (st == LUA_YIELD) {
        if (r->op != OP_NONE) return;           /* waiting for I/O */
        lua_pushliteral(r->co, "action yielded without a pending tcp operation");
        st = LUA_ERRRUN;
        nres = 0;
    }
    run_finish(r, st, nres);
}

/* clears the pending operation; the caller pushes results and resumes */
static void op_end(run_t *r) {
    sock_t *s = r->op_sock;
    if (r->op == OP_CONNECT) s->cn = NULL;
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
        lua_pushlstring(r->co, s->len ? s->buf : "", s->len);
        s->len = 0;
        n++;
    } else {
        sock_close(s);      /* a half-done connect or write is unusable */
    }
    resume(r, n);
}

static int op_wait(lua_State *L, run_t *r, sock_t *s, int op) {
    r->op = op;
    r->op_sock = s;
    if (op == OP_CONNECT) s->cn = r;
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
    lua_rawgetp(L, LUA_REGISTRYINDEX, &RUNS_KEY);
    lua_pushvalue(L, -2);
    lua_pushlightuserdata(L, r);
    lua_rawset(L, -3);
    lua_pop(L, 2);                  /* the table and the thread */

    lua_xmove(L, r->co, nargs + 1);
    resume(r, nargs);
    return LUATCP_OK;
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

    sock_t *s = lua_newuserdatauv(L, sizeof *s, 0);
    memset(s, 0, sizeof *s);
    s->main_L = r->main_L;
    luaL_setmetatable(L, MT_NAME);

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
        luaL_argcheck(L, n > 0 && (lua_Unsigned)n <= MAX_READ_N, 2, "read size out of range");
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

    int rc = uv_read_start((uv_stream_t *)&s->tcp, on_alloc, on_read);
    if (rc < 0) return push_uv_error(L, rc);
    return op_wait(L, r, s, OP_READ);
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
    {"__close", l_close},
    {NULL, NULL}
};

void luatcp_add_module(lua_State *L, const char *name)
{
    #ifdef SIGPIPE
        signal(SIGPIPE, SIG_IGN);
    #endif
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &RUNS_KEY);

    luaL_newmetatable(L, MT_NAME);
    luaL_setfuncs(L, tcp_methods, 0);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    lua_newtable(L);
    lua_pushcfunction(L, l_connect);
    lua_setfield(L, -2, "connect");
    lua_setglobal(L, name);
}
