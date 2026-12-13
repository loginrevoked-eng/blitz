#include <uv.h>

#include <stdio.h>
#include <stdlib.h>

#include <luajit.h>
#include <lauxlib.h>
#include <lualib.h>
#include "logger.h"
#include "luapi.h"

static FILE *lua_log_file;
static int lua_log_file_cleanup_registered;

static void close_lua_log_file(void)
{
    core_logger_set_file(NULL);
    if (lua_log_file) {
        fclose(lua_log_file);
        lua_log_file = NULL;
    }
}

static const char *check_formatted_message(lua_State *L, int first_arg, int *pop_result)
{
    int last_arg = lua_gettop(L);
    int arg_count = last_arg - first_arg + 1;
    if (arg_count <= 0) {
        luaL_error(L, "expected a format string");
        return NULL;
    }
    if (arg_count == 1) {
        *pop_result = 0;
        return luaL_checkstring(L, first_arg);
    }

    lua_getglobal(L, "string");
    lua_getfield(L, -1, "format");
    lua_remove(L, -2);
    for (int i = first_arg; i <= last_arg; i++)
        lua_pushvalue(L, i);
    if (lua_pcall(L, arg_count, 1, 0) != LUA_OK)
        lua_error(L);

    *pop_result = 1;
    return luaL_checkstring(L, -1);
}

#define DEFINE_LOG_WRAPPER(name) \
    static int l_##name(lua_State *L) \
    { \
        int pop_result; \
        const char *message = check_formatted_message(L, 1, &pop_result); \
        core_logger_##name("%s", message); \
        if (pop_result) lua_pop(L, 1); \
        return 0; \
    }

DEFINE_LOG_WRAPPER(debug)
DEFINE_LOG_WRAPPER(log)
DEFINE_LOG_WRAPPER(info)
DEFINE_LOG_WRAPPER(sui)
DEFINE_LOG_WRAPPER(warn)
DEFINE_LOG_WRAPPER(error)
DEFINE_LOG_WRAPPER(fatal)

static int l_info_m(lua_State *L)
{
    int endl = lua_toboolean(L, 1);
    int pop_result;
    const char *message = check_formatted_message(L, 2, &pop_result);
    core_logger_info_m(endl, "%s", message);
    if (pop_result) lua_pop(L, 1);
    return 0;
}

static int l_set_level(lua_State *L)
{
    lua_Integer level = luaL_checkinteger(L, 1);
    luaL_argcheck(L, level >= CORE_LOGGER_DEBUG && level <= CORE_LOGGER_OFF, 1,
                  "logger level out of range");
    core_logger_set_level((enum core_logger_level)level);
    return 0;
}

static int l_get_level(lua_State *L)
{
    lua_pushinteger(L, core_logger_get_level());
    return 1;
}

static int l_set_off(lua_State *L)
{
    lua_pushinteger(L, core_logger_set_off());
    return 1;
}

/* Lua accepts a path or nil (stdout); the native API accepts FILE *. */
static int l_set_file(lua_State *L)
{
    if (lua_isnoneornil(L, 1)) {
        core_logger_set_file(NULL);
        if (lua_log_file) {
            fclose(lua_log_file);
            lua_log_file = NULL;
        }
        return 0;
    }

    const char *path = luaL_checkstring(L, 1);
    FILE *file = fopen(path, "a");
    if (!file)
        return luaL_error(L, "cannot open logger file '%s'", path);

    FILE *previous = lua_log_file;
    core_logger_set_file(file);
    lua_log_file = file;
    if (!lua_log_file_cleanup_registered) {
        if (atexit(close_lua_log_file) != 0) {
            core_logger_set_file(previous);
            lua_log_file = previous;
            fclose(file);
            return luaL_error(L, "cannot register logger file cleanup");
        }
        lua_log_file_cleanup_registered = 1;
    }
    if (previous) fclose(previous);
    return 0;
}

static int l_enable_ansi(lua_State *L)
{
    lua_pushboolean(L, core_logger_enable_ansi());
    return 1;
}

static int l_enable_colored_tags(lua_State *L)
{
    core_logger_enable_colored_tags();
    return 0;
}

static int l_init(lua_State *L)
{
    lua_Integer level = luaL_checkinteger(L, 1);
    luaL_argcheck(L, level >= CORE_LOGGER_DEBUG && level <= CORE_LOGGER_OFF, 1,
                  "logger level out of range");
    core_logger_init((enum core_logger_level)level);
    return 0;
}

static int l_panic(lua_State *L)
{
    int err = (int)luaL_checkinteger(L, 1);
    int pop_result;
    const char *message = check_formatted_message(L, 2, &pop_result);
    core_logger_panic(err, "%s", message);
    if (pop_result) lua_pop(L, 1);
    return 0;
}

static const luaL_Reg logger_functions[] = {
    {"core_logger_set_level", l_set_level},
    {"core_logger_get_level", l_get_level},
    {"core_logger_set_off", l_set_off},
    {"core_logger_set_file", l_set_file},
    {"core_logger_enable_ansi", l_enable_ansi},
    {"core_logger_enable_colored_tags", l_enable_colored_tags},
    {"core_logger_init", l_init},
    {"core_logger_debug", l_debug},
    {"core_logger_log", l_log},
    {"core_logger_info", l_info},
    {"core_logger_sui", l_sui},
    {"sui", l_sui},
    {"core_logger_info_m", l_info_m},
    {"core_logger_warn", l_warn},
    {"core_logger_error", l_error},
    {"core_logger_fatal", l_fatal},
    {"core_logger_panic", l_panic},
    {NULL, NULL}
};

void core_logger_add_lua_module(lua_State *L, char *name)
{
    lua_newtable(L);
    luaL_register(L, NULL, logger_functions);
    lua_pushinteger(L, CORE_LOGGER_DEBUG);
    lua_setfield(L, -2, "CORE_LOGGER_DEBUG");
    lua_pushinteger(L, CORE_LOGGER_INFO);
    lua_setfield(L, -2, "CORE_LOGGER_INFO");
    lua_pushinteger(L, CORE_LOGGER_SUI);
    lua_setfield(L, -2, "CORE_LOGGER_SUI");
    lua_pushinteger(L, CORE_LOGGER_WARN);
    lua_setfield(L, -2, "CORE_LOGGER_WARN");
    lua_pushinteger(L, CORE_LOGGER_ERROR);
    lua_setfield(L, -2, "CORE_LOGGER_ERROR");
    lua_pushinteger(L, CORE_LOGGER_FATAL);
    lua_setfield(L, -2, "CORE_LOGGER_FATAL");
    lua_pushinteger(L, CORE_LOGGER_MANDATORY_INFO);
    lua_setfield(L, -2, "CORE_LOGGER_MANDATORY_INFO");
    lua_pushinteger(L, CORE_LOGGER_OFF);
    lua_setfield(L, -2, "CORE_LOGGER_OFF");
#define SET_ANSI(name) do { \
    lua_pushstring(L, CORE_ANSI_##name); \
    lua_setfield(L, -2, "CORE_ANSI_" #name); \
} while (0)
    SET_ANSI(RESET);
    SET_ANSI(BLACK);
    SET_ANSI(RED);
    SET_ANSI(GREEN);
    SET_ANSI(YELLOW);
    SET_ANSI(BLUE);
    SET_ANSI(MAGENTA);
    SET_ANSI(CYAN);
    SET_ANSI(WHITE);
    SET_ANSI(BOLD);
#undef SET_ANSI
    lua_setglobal(L, name);
}
