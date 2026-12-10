#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/module/pvtable.h"

#define TELNET_TIMEOUT_MS 5000u
#define TELNET_BANNER_MAX 256u

typedef struct {
    const host_plugin_api_t *host;
} telnet_plugin_t;

typedef struct {
    const host_plugin_api_t *host;
    core_uvtcp_t *tcp;
    plugin_action_done_fn done;
    void *done_context;
    char ip[16];
} telnet_action_t;

static void finish_action(telnet_action_t *action,
                          host_plugin_action_status_t status)
{
    if (action->tcp)
    {
        action->host->uv_tcp.close(action->tcp);
    }
    action->done(action->done_context, status);
    free(action);
}

static void on_banner(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                      int uv_status, const void *data, size_t length,
                      void *userdata)
{
    (void)tcp;
    (void)uv_status;
    telnet_action_t *action = userdata;
    if ((status == CORE_UVTCP_OK || status == CORE_UVTCP_EOF || status == CORE_UVTCP_TIMEOUT) && data && length)
    {
        char banner[TELNET_BANNER_MAX + 1];
        size_t used = 0;
        const unsigned char *bytes = data;
        for (size_t i = 0; i < length && used < TELNET_BANNER_MAX; i++)
        {
            unsigned char ch = bytes[i];
            if (ch >= 32 && ch <= 126)
            {
                banner[used++] = (char)ch;
            }
            else if ((ch == '\r' || ch == '\n' || ch == '\t') && used && banner[used - 1] != ' ')
            {
                banner[used++] = ' ';
            }
        }
        while (used && banner[used - 1] == ' ')
        {
            used--;
        }
        banner[used] = '\0';
        if (used && action->host->logging.info)
        {
            action->host->logging.info("Telnet %s:23 banner: %s", action->ip, banner);
        }
        finish_action(action, HOST_PLUGIN_ACTION_SUCCESS);
        return;
    }

    if (action->host->logging.debug)
    {
        const char *message = action->host->uv_tcp.status_string(status);
        action->host->logging.debug("telnet: banner read failed for %s: %s", action->ip, message ? message : "unknown TCP error");
    }
    finish_action(action, HOST_PLUGIN_ACTION_ERROR_OCCURRED);
}

static void on_connected(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                         int uv_status, const void *data, size_t length,
                         void *userdata)
{
    (void)tcp;
    (void)uv_status;
    (void)data;
    (void)length;
    telnet_action_t *action = userdata;
    if (status != CORE_UVTCP_OK)
    {
        if (action->host->logging.debug)
        {
            const char *message = action->host->uv_tcp.status_string(status);
            action->host->logging.debug("telnet: connection to %s:23 failed: %s", action->ip, message ? message : "unknown TCP error");
        }
        finish_action(action, HOST_PLUGIN_ACTION_ERROR_OCCURRED);
        return;
    }

    status = action->host->uv_tcp.read(action->tcp, CORE_UVTCP_READ_ANY, 0, TELNET_TIMEOUT_MS, on_banner, action);
    if (status != CORE_UVTCP_OK)
    {
        if (action->host->logging.debug)
        {
            const char *message = action->host->uv_tcp.status_string(status);
            action->host->logging.debug("telnet: could not start banner read for %s: %s", action->ip, message ? message : "unknown TCP error");
        }
        finish_action(action, HOST_PLUGIN_ACTION_ERROR_OCCURRED);
    }
}

static int telnet_init(const host_plugin_api_t *host, void **plugin_state)
{
    if (!host || !plugin_state || host->abi_version != HOST_PLUGIN_ABI_VERSION || host->struct_size < sizeof(*host) || !host->core.get_uv_loop || !host->uv_tcp.connect || !host->uv_tcp.read || !host->uv_tcp.close || !host->uv_tcp.status_string)
    {
        return 0;
    }

    telnet_plugin_t *plugin = malloc(sizeof(*plugin));
    if (!plugin)
    {
        return 0;
    }
    plugin->host = host;
    *plugin_state = plugin;
    return 1;
}

static int telnet_portrule(void *plugin_state, uint16_t port)
{
    (void)plugin_state;
    return port == 23;
}

static int telnet_action(void *plugin_state, uint32_t ip, uint16_t port,
                         plugin_action_done_fn done, void *done_context)
{
    telnet_plugin_t *plugin = plugin_state;
    if (!plugin || !done || port != 23)
    {
        return 0;
    }

    char ip_text[16];
    if (uv_inet_ntop(AF_INET, &ip, ip_text, sizeof(ip_text)) < 0)
    {
        return 0;
    }

    telnet_action_t *action = calloc(1, sizeof(*action));
    if (!action)
    {
        return 0;
    }
    action->host = plugin->host;
    action->done = done;
    action->done_context = done_context;
    snprintf(action->ip, sizeof(action->ip), "%s", ip_text);

    core_uvtcp_status_t status = action->host->uv_tcp.connect(action->host->core.get_uv_loop(action->host->core_context), action->ip, port, TELNET_TIMEOUT_MS, on_connected, action, &action->tcp);
    if (status != CORE_UVTCP_OK)
    {
        if (action->host->logging.debug)
        {
            const char *message = action->host->uv_tcp.status_string(status);
            action->host->logging.debug("telnet: could not start connection to %s: %s", action->ip, message ? message : "unknown TCP error");
        }
        free(action);
        return 0;
    }
    return 1;
}

static void telnet_close(void *plugin_state)
{
    free(plugin_state);
}

static const plugin_vtable_t telnet_vtable = {
    .abi_version = PLUGIN_VTABLE_ABI_VERSION,
    .struct_size = sizeof(plugin_vtable_t),
    .name = "telnet",
    .init = telnet_init,
    .portrule = telnet_portrule,
    .action = telnet_action,
    .close = telnet_close,
};

const plugin_vtable_t *sqwidward_plugin_v1(void)
{
    return &telnet_vtable;
}
