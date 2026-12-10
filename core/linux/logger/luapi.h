#ifndef CORE_LOGGER_LUAPI_H
#define CORE_LOGGER_LUAPI_H

typedef struct lua_State lua_State;

void core_logger_add_lua_module(lua_State *L, char *name);

#endif /* CORE_LOGGER_LUAPI_H */
