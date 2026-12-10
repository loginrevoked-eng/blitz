#ifndef SQWIDWARD_PLUGIN_VTABLE_H
#define SQWIDWARD_PLUGIN_VTABLE_H

#include <stdint.h>

#include "abi.h"

#define PLUGIN_VTABLE_ABI_VERSION HOST_PLUGIN_ABI_VERSION
#define PLUGIN_VTABLE_ENTRY_SYMBOL "sqwidward_plugin_v1"

/* Reports the final result of an asynchronous module action to the host. */
typedef void (*plugin_action_done_fn)(void *context,
                                      host_plugin_action_status_t status);

typedef struct plugin_vtable {
    uint32_t abi_version;
    uint32_t struct_size;
    const char *name;

    /* Return 1 on success and store plugin-owned state in *plugin_state. */
    int (*init)(const host_plugin_api_t *host, void **plugin_state);

    /* Return nonzero when this plugin wants to handle the port. */
    int (*portrule)(void *plugin_state, uint16_t port);

    /* Return 1 when accepted and call done exactly once on completion. `done`
     * may run before action returns. Return 0 if it cannot start; in that case
     * do not call done. `ip` is an IPv4 address in network byte order. */
    int (*action)(void *plugin_state, uint32_t ip, uint16_t port,
                  plugin_action_done_fn done, void *done_context);

    /* Called once after the plugin has no outstanding actions or TCP work. */
    void (*close)(void *plugin_state);
} plugin_vtable_t;

typedef const plugin_vtable_t *(*plugin_vtable_entry_fn)(void);

/* Returns nonzero when the descriptor has a supported ABI and all required
 * methods. */
int plugin_vtable_is_valid(const plugin_vtable_t *vtable);

#endif
