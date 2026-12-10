#ifndef SQWIDWARD_ABI_H
#define SQWIDWARD_ABI_H

#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#include "../win32/core.h"
#else
#include "../linux/core.h"
#endif
#include "../linux/core-uvtcp.h"

#define HOST_PLUGIN_ABI_VERSION 3u

typedef enum host_plugin_action_status {
    HOST_PLUGIN_ACTION_SUCCESS = 0,
    HOST_PLUGIN_ACTION_ERROR_OCCURRED = 1,
    HOST_PLUGIN_ACTION_CRITICAL_ERROR = 2
} host_plugin_action_status_t;

typedef struct host_logging_api {
    void (*debug)(const char *fmt, ...);
    void (*log)(const char *fmt, ...);
    void (*info)(const char *fmt, ...);
    void (*info_m)(int endl, const char *fmt, ...);
    void (*warn)(const char *fmt, ...);
    void (*error)(const char *fmt, ...);
    void (*fatal)(const char *fmt, ...);
} host_logging_api_t;

typedef struct host_core_api {
    core_error_t (*get_last_error)(void *context);
    const char *(*error_name)(core_error_t error);
    const char *(*error_to_string)(core_error_t error);
    int (*stats_summary)(void *context, char *out, uint32_t cap);
    uint32_t (*get_active_coros)(void *context);
    uint32_t (*get_max_coro)(void *context);
    uv_loop_t *(*get_uv_loop)(void *context);
} host_core_api_t;

/* TCP calls may be made outside an action, but must run on the engine loop's
 * thread. Their callbacks run on that thread. Each connection allows one
 * in-flight operation. Methods are NULL when this host platform has no TCP
 * implementation. */
typedef struct host_uv_tcp_api {
    uint32_t abi_version;
    uint32_t struct_size;

    core_uvtcp_status_t (*connect)(uv_loop_t *loop,
                                    const char *ip, uint16_t port,
                                    unsigned timeout_ms,
                                    core_uvtcp_callback callback,
                                    void *userdata,
                                    core_uvtcp_t **out_tcp);
    core_uvtcp_status_t (*read)(core_uvtcp_t *tcp,
                                 core_uvtcp_read_mode_t mode, size_t length,
                                 unsigned timeout_ms,
                                 core_uvtcp_callback callback,
                                 void *userdata);
    core_uvtcp_status_t (*write)(core_uvtcp_t *tcp,
                                  const void *data, size_t length,
                                  unsigned timeout_ms,
                                  core_uvtcp_callback callback,
                                  void *userdata);
    core_uvtcp_status_t (*start_tls)(core_uvtcp_t *tcp,
                                      const char *hostname, int verify,
                                      unsigned timeout_ms,
                                      core_uvtcp_callback callback,
                                      void *userdata);
    void (*close)(core_uvtcp_t *tcp);
    const char *(*status_string)(core_uvtcp_status_t status);
} host_uv_tcp_api_t;

typedef struct host_plugin_api {
    uint32_t abi_version;
    uint32_t struct_size;
    void *core_context;
    host_logging_api_t logging;
    host_core_api_t core;
    host_uv_tcp_api_t uv_tcp;
} host_plugin_api_t;

/* Initializes an engine-owned API table for a plugin. The table and core
 * context must outlive every plugin using them. */
#ifdef __cplusplus
extern "C" {
#endif
int host_plugin_api_init(host_plugin_api_t *api, core_t *core);
#ifdef __cplusplus
}
#endif

#endif
