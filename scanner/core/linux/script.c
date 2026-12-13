#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <uv.h>              /* same order as before: uv.h ahead of luatcp.h / lua headers */

#include "luatcp.h"
#include <lauxlib.h>
#include <lualib.h>

#include "script.h"
#include "fs.h"
#include "logger/logger.h"
#include "logger/luapi.h"

typedef struct {
    char *name;
    int portrule_ref;
    int action_ref;
} script_export_t;

typedef struct {
    script_export_t *exports;
    uint32_t len;
    uint32_t cap;
} script_export_list_t;

struct script_engine {
    lua_State *L;
    script_export_list_t scripts;
    unsigned op_timeout_ms;     /* per connect/read/write */
    se_error_t last_error;
};

/* context of one running action */
typedef struct {
    script_engine_t *s;
    char ip[48];
    uint16_t port;
    uint32_t script;
    script_done_fn done;
    void *done_ud;
} action_t;

static void report_error(script_engine_t *s, lua_State *co, const char *what) {
    const char *msg = lua_tostring(co, -1);
    luaL_traceback(s->L, co, msg ? msg : "(error object is not a string)", 0);
    core_logger_error("[%s] %s", what, lua_tostring(s->L, -1));
    lua_pop(s->L, 1);
}

static void set_last_error(script_engine_t *s, se_error_t error);

static int push_field_case_insensitive(lua_State *L, int table_index,
                                       const char *field_name)
{
    int absolute_index = table_index > 0 || table_index <= LUA_REGISTRYINDEX
        ? table_index
        : lua_gettop(L) + table_index + 1;
    lua_pushnil(L);
    while (lua_next(L, absolute_index) != 0)
    {
        if (lua_type(L, -2) == LUA_TSTRING &&
            strcasecmp(lua_tostring(L, -2), field_name) == 0)
        {
            lua_remove(L, -2);
            return 1;
        }
        lua_pop(L, 1);
    }
    lua_pushnil(L);
    return 0;
}

static int push_global_case_insensitive(lua_State *L, const char *name)
{
    lua_getglobal(L, "_G");
    int found = push_field_case_insensitive(L, -1, name);
    lua_remove(L, -2);
    return found;
}

typedef struct {
    script_engine_t *script;
    int done;
    int success;
} script_test_run_t;

static void on_test_done(lua_State *co, int status, int nres, void *userdata)
{
    script_test_run_t *run = userdata;
    run->done = 1;
    if (status != LUA_OK)
    {
        report_error(run->script, co, "test");
        set_last_error(run->script, SE_ERROR_TEST_RUNTIME);
        return;
    }

    if (nres > 0 && lua_isstring(co, -nres))
    {
        core_logger_info("script test result: %s", lua_tostring(co, -nres));
    }
    run->success = 1;
    set_last_error(run->script, SE_ERROR_NONE);
}

const char *se_error_name(se_error_t error) {
    static const char *const names[] = {
        "SE_ERROR_NONE",
        "SE_ERROR_INVALID_ARGUMENT",
        "SE_ERROR_OUT_OF_MEMORY",
        "SE_ERROR_FILE_READ",
        "SE_ERROR_PATH_TOO_LONG",
        "SE_ERROR_LUA_COMPILE",
        "SE_ERROR_LUA_RUNTIME",
        "SE_ERROR_INVALID_EXPORTS",
        "SE_ERROR_ACTION_START",
        "SE_ERROR_TEST_RUNTIME"
    };
    return (unsigned)error < sizeof(names) / sizeof(names[0]) ? names[error] : "SE_ERROR_UNKNOWN";
}

const char *se_error_to_string(se_error_t error) {
    static const char *const messages[] = {
        "no error",
        "invalid script engine or argument",
        "out of memory",
        "could not read script file",
        "script path is too long",
        "Lua could not compile the script",
        "script raised an error while loading",
        "script must return a table with portrule and action functions",
        "could not start script action",
        "Lua raised an error while running test()"
    };
    return (unsigned)error < sizeof(messages) / sizeof(messages[0]) ? messages[error] : "unknown script error";
}

static void set_last_error(script_engine_t *s, se_error_t error) {
    if (s) s->last_error = error;
}

static void remove_global(lua_State *L, const char *name)
{
    lua_pushnil(L);
    lua_setglobal(L, name);
}

static int set_hotloop_threshold(lua_State *L, uint32_t threshold)
{
    char option[64];
    snprintf(option, sizeof(option), "require('jit.opt').start('hotloop=%u')", threshold);
    if (luaL_loadstring(L, option) != 0 || lua_pcall(L, 0, 0, 0) != 0)
    {
        core_logger_error("could not set LuaJIT hotloop threshold: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
        return 0;
    }
    return 1;
}

/* ---- lifetime ---- */

script_engine_t *script_engine_new(unsigned op_timeout_ms, int sandboxed,
                                   uint32_t lua_hotloop_threshold) {
    script_engine_t *s = calloc(1, sizeof *s);
    if (!s) {
        core_logger_error("out of memory");
        return NULL;
    }
    s->op_timeout_ms = op_timeout_ms;
    s->last_error = SE_ERROR_NONE;

    s->L = luaL_newstate();
    if (!s->L) {
        core_logger_error("cannot create Lua state: out of memory");
        free(s);
        return NULL;
    }
    core_logger_debug("created LuaJIT state");
    luaL_openlibs(s->L);
    core_logger_debug("opened LuaJIT standard libraries");
    if (!set_hotloop_threshold(s->L, lua_hotloop_threshold))
    {
        lua_close(s->L);
        free(s);
        return NULL;
    }
    if (sandboxed)
    {
        const char *disabled_globals[] = {
            "collectgarbage", "debug", "dofile", "ffi", "getfenv", "io",
            "jit", "load", "loadfile", "loadstring", "module", "newproxy",
            "os", "package", "require", "setfenv", "thread"
        };
        for (size_t i = 0; i < sizeof(disabled_globals) / sizeof(disabled_globals[0]); i++)
            remove_global(s->L, disabled_globals[i]);
    }
    core_logger_debug("LuaJIT hotloop threshold set to %u; sandbox=%s",
                      lua_hotloop_threshold, sandboxed ? "enabled" : "disabled");
    luatcp_add_module(s->L, "tcp");
    core_logger_debug("registered Lua tcp module");
    return s;
}

void script_engine_add_logger_module(script_engine_t *s, char *name) {
    if (!s || !s->L || !name) return;
    core_logger_add_lua_module(s->L, name);
}

void script_engine_free(script_engine_t *s) {
    if (!s) return;
    if (s->L) lua_close(s->L);
    for (uint32_t i = 0; i < s->scripts.len; i++) free(s->scripts.exports[i].name);
    free(s->scripts.exports);
    free(s);
}

se_error_t script_engine_last_error(const script_engine_t *s) {
    return s ? s->last_error : SE_ERROR_INVALID_ARGUMENT;
}

/* ---- loading ---- */

int script_load(script_engine_t *s, const char *path) {
    if (!s || !s->L || !path) {
        set_last_error(s, SE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    core_logger_debug("compiling Lua script: %s", path);
    set_last_error(s, SE_ERROR_NONE);
    lua_State *L = s->L;
    script_export_list_t *list = &s->scripts;

    char *source = NULL;
    size_t source_len = 0;
    if (!fs_read_file(path, &source, &source_len)) {
        core_logger_error("cannot read script: %s", path);
        set_last_error(s, SE_ERROR_FILE_READ);
        return 0;
    }

    size_t path_len = strlen(path);
    if (path_len > SIZE_MAX - 2) {
        free(source);
        core_logger_error("script path is too long");
        set_last_error(s, SE_ERROR_PATH_TOO_LONG);
        return 0;
    }
    char *chunk_name = malloc(path_len + 2);
    if (!chunk_name) {
        free(source);
        core_logger_error("out of memory");
        set_last_error(s, SE_ERROR_OUT_OF_MEMORY);
        return 0;
    }
    chunk_name[0] = '@';
    memcpy(chunk_name + 1, path, path_len + 1);
    int load_status = luaL_loadbuffer(L, source, source_len, chunk_name);
    free(chunk_name);
    free(source);

    if (load_status != LUA_OK) {
        core_logger_error("%s", lua_tostring(L, -1));
        lua_pop(L, 1);
        set_last_error(s, SE_ERROR_LUA_COMPILE);
        return 0;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        core_logger_error("%s", lua_tostring(L, -1));
        lua_pop(L, 1);
        set_last_error(s, SE_ERROR_LUA_RUNTIME);
        return 0;
    }
    if (!lua_istable(L, -1)) goto bad;
    lua_getfield(L, -1, "portrule");
    if (lua_type(L, -1) != LUA_TFUNCTION) { lua_pop(L, 1); goto bad; }
    lua_getfield(L, -2, "action");
    if (lua_type(L, -1) != LUA_TFUNCTION) { lua_pop(L, 2); goto bad; }

    if (list->len == list->cap) {
        uint32_t cap = list->cap ? list->cap * 2 : 8;
        script_export_t *n = realloc(list->exports, cap * sizeof *n);
        if (!n) { lua_pop(L, 3); set_last_error(s, SE_ERROR_OUT_OF_MEMORY); return 0; }
        list->exports = n;
        list->cap = cap;
    }

    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    if (back && (!slash || back > slash)) slash = back;
    script_export_t *e = &list->exports[list->len];
    e->name = strdup(slash ? slash + 1 : path);
    if (!e->name) { lua_pop(L, 3); set_last_error(s, SE_ERROR_OUT_OF_MEMORY); return 0; }

    e->action_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    e->portrule_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pop(L, 1);
    list->len++;
    core_logger_debug("loaded Lua script exports: %s", e->name);
    set_last_error(s, SE_ERROR_NONE);
    return 1;

bad:
    core_logger_error("%s: must return { portrule = function, action = function }", path);
    lua_pop(L, 1);
    set_last_error(s, SE_ERROR_INVALID_EXPORTS);
    return 0;
}

int script_test_file(script_engine_t *s, const char *path)
{
    if (!s || !s->L || !path || !*path)
    {
        set_last_error(s, SE_ERROR_INVALID_ARGUMENT);
        return 0;
    }

    set_last_error(s, SE_ERROR_NONE);
    char *source = NULL;
    size_t source_len = 0;
    if (!fs_read_file(path, &source, &source_len))
    {
        core_logger_error("cannot read script: %s", path);
        set_last_error(s, SE_ERROR_FILE_READ);
        return 0;
    }

    size_t path_len = strlen(path);
    if (path_len > SIZE_MAX - 2)
    {
        free(source);
        set_last_error(s, SE_ERROR_PATH_TOO_LONG);
        return 0;
    }
    char *chunk_name = malloc(path_len + 2);
    if (!chunk_name)
    {
        free(source);
        set_last_error(s, SE_ERROR_OUT_OF_MEMORY);
        return 0;
    }
    chunk_name[0] = '@';
    memcpy(chunk_name + 1, path, path_len + 1);
    lua_State *L = s->L;
    int load_status = luaL_loadbuffer(L, source, source_len, chunk_name);
    free(chunk_name);
    free(source);
    if (load_status != LUA_OK)
    {
        core_logger_error("%s", lua_tostring(L, -1));
        lua_pop(L, 1);
        set_last_error(s, SE_ERROR_LUA_COMPILE);
        return 0;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK)
    {
        core_logger_error("%s", lua_tostring(L, -1));
        lua_pop(L, 1);
        set_last_error(s, SE_ERROR_LUA_RUNTIME);
        return 0;
    }

    if (lua_istable(L, -1))
    {
        push_field_case_insensitive(L, -1, "test");
        if (lua_type(L, -1) == LUA_TFUNCTION)
        {
            lua_remove(L, -2);
        }
        else
        {
            lua_pop(L, 1);
            lua_pop(L, 1);
            push_global_case_insensitive(L, "test");
        }
    }
    else
    {
        lua_pop(L, 1);
        push_global_case_insensitive(L, "test");
    }

    if (lua_type(L, -1) != LUA_TFUNCTION)
    {
        lua_pop(L, 1);
        core_logger_error("%s: expected a test() function", path);
        set_last_error(s, SE_ERROR_INVALID_EXPORTS);
        return 0;
    }

    script_test_run_t run = { s, 0, 0 };
    luatcp_error_t err = luatcp_start(L, 0, s->op_timeout_ms, on_test_done, &run);
    if (err != LUATCP_OK)
    {
        core_logger_error("[%s] could not start test coroutine: %s", path,
                          luatcp_error_to_string(err));
        set_last_error(s, SE_ERROR_ACTION_START);
        return 0;
    }

    uv_run(uv_default_loop(), UV_RUN_DEFAULT);
    if (!run.done)
    {
        core_logger_error("[%s] test coroutine stopped without completing", path);
        set_last_error(s, SE_ERROR_TEST_RUNTIME);
        return 0;
    }
    return run.success;
}

uint32_t script_count(const script_engine_t *s) {
    return s ? s->scripts.len : 0;
}

/* ---- scheduling ---- */

int script_matches(script_engine_t *s, uint32_t index, uint16_t port) {
    if (!s || !s->L || index >= s->scripts.len) {
        set_last_error(s, SE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    set_last_error(s, SE_ERROR_NONE);
    lua_State *L = s->L;
    const script_export_t *e = &s->scripts.exports[index];

    lua_rawgeti(L, LUA_REGISTRYINDEX, e->portrule_ref);
    lua_pushinteger(L, port);
    if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        core_logger_error("[%s] portrule: %s", e->name, msg ? msg : "(error)");
        lua_pop(L, 1);
        set_last_error(s, SE_ERROR_LUA_RUNTIME);
        return 0;
    }
    int yes = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return yes;
}

static void on_action_done(lua_State *co, int status, int nres, void *ud) {
    action_t *a = ud;
    script_engine_t *s = a->s;
    const char *name = s->scripts.exports[a->script].name;

    if (status != LUA_OK) {
        report_error(s, co, name);
        set_last_error(s, SE_ERROR_LUA_RUNTIME);
    } else if (nres > 0 && lua_isstring(co, -nres)) {
        core_logger_debug("\r\x1b[2K%s:%u %s: %s", a->ip, (unsigned)a->port, name, lua_tostring(co, -nres));
    }

    if (a->done) a->done(a->done_ud);   /* a slot is free */
    free(a);
}

int script_start_action(script_engine_t *s, uint32_t index,
                        const char *ip, uint16_t port,
                        script_done_fn done, void *done_ud) {
    if (!s || !s->L || index >= s->scripts.len || !ip) {
        set_last_error(s, SE_ERROR_INVALID_ARGUMENT);
        return 0;
    }
    set_last_error(s, SE_ERROR_NONE);
    lua_State *L = s->L;

    action_t *a = malloc(sizeof *a);
    if (!a) {
        core_logger_error("out of memory, action dropped");
        set_last_error(s, SE_ERROR_OUT_OF_MEMORY);
        return 0;
    }
    a->s = s;
    snprintf(a->ip, sizeof a->ip, "%s", ip);
    a->port = port;
    a->script = index;
    a->done = done;
    a->done_ud = done_ud;

    lua_rawgeti(L, LUA_REGISTRYINDEX, s->scripts.exports[index].action_ref);
    lua_createtable(L, 0, 2);
    lua_pushstring(L, a->ip);
    lua_setfield(L, -2, "ip");
    lua_pushinteger(L, port);
    lua_setfield(L, -2, "port");

    luatcp_error_t err = luatcp_start(L, 1, s->op_timeout_ms, on_action_done, a);
    if (err != LUATCP_OK) {
        core_logger_error("cannot start action: %s", luatcp_error_to_string(err));
        free(a);
        set_last_error(s, SE_ERROR_ACTION_START);
        return 0;
    }
    set_last_error(s, SE_ERROR_NONE);
    return 1;
}

