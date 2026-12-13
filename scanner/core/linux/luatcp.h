#ifndef LUATCP_H
#define LUATCP_H

#include <luajit.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LUATCP_OK = 0,
    LUATCP_ERR_UV,
    LUATCP_ERR_EOF,
    LUATCP_ERR_CLOSED,
    LUATCP_ERR_INVALID_ADDRESS,
    LUATCP_ERR_NOMEM,
    LUATCP_ERR_NOT_IN_COROUTINE,
    LUATCP_ERR_BUSY,
    LUATCP_ERR_TIMEOUT,
    LUATCP_ERR_TOO_BIG
} luatcp_error_t;

const char *luatcp_error_to_string(luatcp_error_t err);

const char *luatcp_error_name(luatcp_error_t err);

void luatcp_add_module(lua_State *L, const char *name);

/* Lua API: tcp.spawn(coroutine) starts a new coroutine as an independently
 * managed TCP task. tcp.gather(tasks) yields until all tasks finish and returns
 * an array of { ok = boolean, values = {...} } or { ok = false, error = ... }.
 * TCP operations inside spawned tasks use the same per-operation timeout as
 * the parent action. */

/* Called exactly once when a coroutine ends. On LUA_OK its nres results are
   on top of co's stack; otherwise the error object is on top. */
typedef void (*luatcp_done_cb)(lua_State *co, int status, int nres, void *ud);

/* Pops a function and its nargs arguments from L (the main state) and runs
   them as a coroutine that may use the tcp module. timeout_ms applies to each
   connect/read/write. Sockets it opened are closed when it ends.
   If this returns an error, done is not called. */
luatcp_error_t luatcp_start(lua_State *L, int nargs, unsigned timeout_ms,
                            luatcp_done_cb done, void *ud);

#ifdef __cplusplus
}
#endif

#endif
