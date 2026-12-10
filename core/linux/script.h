#ifndef SCRIPT_H
#define SCRIPT_H

#include <stdint.h>

/* Owns the Lua state and the loaded scripts. Opaque: no Lua types leak out. */
typedef struct script_engine script_engine_t;

typedef enum {
    SE_ERROR_NONE = 0,
    SE_ERROR_INVALID_ARGUMENT,
    SE_ERROR_OUT_OF_MEMORY,
    SE_ERROR_FILE_READ,
    SE_ERROR_PATH_TOO_LONG,
    SE_ERROR_LUA_COMPILE,
    SE_ERROR_LUA_RUNTIME,
    SE_ERROR_INVALID_EXPORTS,
    SE_ERROR_ACTION_START,
    SE_ERROR_TEST_RUNTIME
} se_error_t;

const char *se_error_name(se_error_t error);
const char *se_error_to_string(se_error_t error);

/* Called exactly once per successfully started action, after it finished.
 * May be called before script_start_action returns. */
typedef void (*script_done_fn)(void *ud);

/* Returns NULL on failure (message logged). */
script_engine_t *script_engine_new(unsigned op_timeout_ms, int sandboxed,
                                    uint32_t lua_hotloop_threshold);

/* NULL-safe. */
void script_engine_free(script_engine_t *s);
void script_engine_add_logger_module(script_engine_t *s, char *name);
/* Returns the engine's most recent script error, or INVALID_ARGUMENT for NULL. */
se_error_t script_engine_last_error(const script_engine_t *s);

/* Load one script file. Returns 1 on success, 0 on failure (message logged). */
int script_load(script_engine_t *s, const char *path);

/* Executes a test script and calls its global test() or returned test()
 * function with no arguments through Luatcp's coroutine. */
int script_test_file(script_engine_t *s, const char *path);

uint32_t script_count(const script_engine_t *s);

/* Runs the portrule of script `index`. Returns 1 if it matches the port. */
int script_matches(script_engine_t *s, uint32_t index, uint16_t port);

/* Starts the action of script `index` for ip:port.
 * Returns 1 if started (done is called later, exactly once).
 * Returns 0 if it could not start (done is NOT called). */
int script_start_action(script_engine_t *s, uint32_t index,
                        const char *ip, uint16_t port,
                        script_done_fn done, void *done_ud);

#endif /* SCRIPT_H */
