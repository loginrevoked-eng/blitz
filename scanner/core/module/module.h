#ifndef SQWIDWARD_MODULE_H
#define SQWIDWARD_MODULE_H

#include <stdint.h>

#include "pvtable.h"

typedef enum module_invoke_result {
    MODULE_INVOKE_ERROR = -1,
    MODULE_INVOKE_NO_MATCH = 0,
    MODULE_INVOKE_STARTED = 1
} module_invoke_result_t;

typedef struct module {
    void *os_library_handle;
    const plugin_vtable_t *vtable;
    void *plugin_state;
    const host_plugin_api_t *host_api;
    char *path;
    uint32_t active_actions;
    uint32_t action_calls;
    uint32_t completion_callbacks;
    int initialized;
    int close_called;
} module_t;

typedef plugin_action_done_fn module_action_done_fn;

/* Calls that run plugin code must stay on the engine's loop thread. A bare
 * name resolves under plugins/ and receives the platform library
 * suffix when omitted. Paths containing a directory are loaded as supplied.
 * Returns NULL on failure. host_api is borrowed and must outlive the module. */
module_t *module_load(const char *name_or_path,
                      const host_plugin_api_t *host_api);

/* Returns 1 on unload. Returns 0 while actions, plugin calls, or completion
 * callbacks are active; the module remains loaded in that case. */
int module_unload(module_t *module);

/* Applies the module's portrule, then starts its action for the target.
 * `ip` is an IPv4 address in network byte order. `done` is required when an
 * action starts and is called once with a host_plugin_action_status_t result. */
module_invoke_result_t module_invoke(module_t *module,
                                     uint32_t ip, uint16_t port,
                                     module_action_done_fn done,
                                     void *done_context);

#endif
