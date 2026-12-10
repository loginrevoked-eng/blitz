#include "abi.h"

#include <string.h>

#ifdef _WIN32
#include "../core/win32/logger/logger.h"
#else
#include "../core/linux/logger/logger.h"
#endif

static core_error_t api_get_last_error(void *context)
{
    const core_t *core = context;
    return core ? core->last_error : CORE_ERROR_INVALID_ARGUMENT;
}

static int api_stats_summary(void *context, char *out, uint32_t cap)
{
    return core_stats_summary((core_t *)context, out, cap);
}

static uint32_t api_get_active_coros(void *context)
{
    const core_t *core = context;
    return core ? core->coros : 0;
}

static uint32_t api_get_max_coro(void *context)
{
    const core_t *core = context;
    return core ? core->max_coro : 0;
}

static uv_loop_t *api_get_uv_loop(void *context)
{
    core_t *core = context;
    return core ? core->loop : NULL;
}

int host_plugin_api_init(host_plugin_api_t *api, core_t *core)
{
    if (!api || !core) return 0;
    memset(api, 0, sizeof(*api));
    api->abi_version = HOST_PLUGIN_ABI_VERSION;
    api->struct_size = sizeof(*api);
    api->core_context = core;

    api->logging.debug = core_logger_debug;
    api->logging.log = core_logger_log;
    api->logging.info = core_logger_info;
    api->logging.info_m = core_logger_info_m;
    api->logging.warn = core_logger_warn;
    api->logging.error = core_logger_error;
    api->logging.fatal = core_logger_fatal;

    api->core.get_last_error = api_get_last_error;
    api->core.error_name = core_error_name;
    api->core.error_to_string = core_error_to_string;
    api->core.stats_summary = api_stats_summary;
    api->core.get_active_coros = api_get_active_coros;
    api->core.get_max_coro = api_get_max_coro;
    api->core.get_uv_loop = api_get_uv_loop;

    api->uv_tcp.abi_version = HOST_PLUGIN_ABI_VERSION;
    api->uv_tcp.struct_size = sizeof(api->uv_tcp);
#ifndef _WIN32
    api->uv_tcp.connect = core_uvtcp_connect;
    api->uv_tcp.read = core_uvtcp_read;
    api->uv_tcp.write = core_uvtcp_write;
    api->uv_tcp.start_tls = core_uvtcp_start_tls;
    api->uv_tcp.close = core_uvtcp_close;
    api->uv_tcp.status_string = core_uvtcp_status_string;
#endif
    return 1;
}
