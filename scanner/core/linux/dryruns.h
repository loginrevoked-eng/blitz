#ifndef SQWIDWARD_DRYRUNS_H
#define SQWIDWARD_DRYRUNS_H

#include "core.h"

/* Creates a temporary LuaJIT engine and logger/tcp APIs, runs the script's
 * test() function without initializing or starting the scanner, and releases
 * the engine. No portrule/action exports are required. */
int core_test_script(core_t *core, char *script_path);

#endif
