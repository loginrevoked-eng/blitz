#include "dryruns.h"

#include <string.h>

#include "logger/logger.h"

int core_test_script(core_t *core, char *script_path)
{
    if (!core || !script_path || !*script_path)
    {
        if (core)
        {
            core->last_error = CORE_ERROR_INVALID_ARGUMENT;
        }
        return 0;
    }

    memset(core, 0, sizeof(*core));
    core->last_error = CORE_ERROR_NONE;
    core->script = script_engine_new(5000, 0, 56);
    if (!core->script)
    {
        core->last_error = CORE_ERROR_SCRIPT_ENGINE;
        return 0;
    }

    script_engine_add_logger_module(core->script, "logger");
    if (!script_test_file(core->script, script_path))
    {
        se_error_t error = script_engine_last_error(core->script);
        core->last_error = error == SE_ERROR_ACTION_START || error == SE_ERROR_TEST_RUNTIME
            ? CORE_ERROR_SCRIPT_ACTION
            : CORE_ERROR_SCRIPT_LOAD;
        script_engine_free(core->script);
        core->script = NULL;
        return 0;
    }

    core_logger_info("Lua script test completed: %s", script_path);
    script_engine_free(core->script);
    core->script = NULL;
    return 1;
}
