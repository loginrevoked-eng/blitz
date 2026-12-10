#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stddef.h>
#include "../../core/module/pvtable.h"

#define PAGE_DOWNLOAD_TIMEOUT_MS 10000u
#define PAGE_PREVIEW_LENGTH 200
#ifndef PAGE_HOSTNAME
#define PAGE_HOSTNAME ""
#endif

#define URL_HTTP_PATH "/"

typedef struct {
    const host_plugin_api_t *host;
} pagedownloader_t;

typedef struct {
    const host_plugin_api_t *host;
    core_uvtcp_t *tcp;
    plugin_action_done_fn done;
    void *done_context;
    char ip[16];
    uint16_t port;
    int plain_fallback;
} page_action_t;

static void finish_action(page_action_t *action,
                         host_plugin_action_status_t status)
{
    if (action->tcp)
    {
        action->host->uv_tcp.close(action->tcp);
    }
    action->done(action->done_context, status);
    free(action);
}

static void fail_action(page_action_t *action, const char *stage,
                        core_uvtcp_status_t status)
{
    const char *message = action->host->uv_tcp.status_string(status);
    if (action->host->logging.debug)
    {
        action->host->logging.debug("pagedownloader: %s failed for %s: %s", stage, action->ip, message ? message : "unknown TCP error");
    }
    finish_action(action, HOST_PLUGIN_ACTION_ERROR_OCCURRED);
}

static const char *find_header_end(const char *response, size_t length,
                                   size_t *header_length)
{
    for (size_t i = 0; i + 3 < length; i++)
    {
        if (response[i] == '\r' && response[i + 1] == '\n' && response[i + 2] == '\r' && response[i + 3] == '\n')
        {
            *header_length = i + 4;
            return response + *header_length;
        }
    }
    return NULL;
}



int content_validate(char *str) {
  if (str == NULL) {
    return 0;
  }

  const char *p = str;
  int has_valid_entry = 0;

  while (*p != '\0') {
    while (*p == ' ' || *p == '\t') {
      p++;
    }

    if (*p == '\n' || *p == '\r' || *p == '#' || *p == '\0') {
      while (*p != '\n' && *p != '\0') {
        p++;
      }
      if (*p == '\n') {
        p++;
      }
      continue;
    }

    if (!isalpha((unsigned char)*p) && *p != '_') {
      return 0;
    }
    p++;

    while (*p != '\0' && *p != '=' && *p != '\n' && *p != '\r') {
      if (!isalnum((unsigned char)*p) && *p != '_') {
        return 0;
      }
      p++;
    }

    if (*p != '=') {
      return 0;
    }
    p++;

    if (*p == '"' || *p == '\'') {
      char quote = *p++;
      while (*p != '\0' && *p != quote) {
        if (quote == '"' && *p == '\\' && *(p + 1) != '\0') {
          p += 2;
          continue;
        }
        if (*p == '\n' || *p == '\r') {
          return 0;
        }
        p++;
      }
      if (*p != quote) {
        return 0;
      }
      p++;

      while (*p == ' ' || *p == '\t') {
        p++;
      }
      if (*p != '\n' && *p != '\r' && *p != '#' && *p != '\0') {
        return 0;
      }
    }

    while (*p != '\n' && *p != '\0') {
      p++;
    }
    if (*p == '\n') {
      p++;
    }

    has_valid_entry = 1;
  }

  return has_valid_entry;
}


static void on_response(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                        int uv_status, const void *data, size_t length,
                        void *userdata)
{
    (void)tcp;
    (void)uv_status;
    page_action_t *action = userdata;
    if (status != CORE_UVTCP_EOF)
    {
        fail_action(action, "response read", status);
        return;
    }

    const char *response = data ? data : "";
    char *response_copy = malloc(length + 1);
    if (!response_copy)
    {
        fail_action(action, "response validation", CORE_UVTCP_NOMEM);
        return;
    }
    memcpy(response_copy, response, length);
    response_copy[length] = '\0';
    int content_is_valid = content_validate(response_copy);
    free(response_copy);

    size_t header_length;
    const char *body = find_header_end(response, length, &header_length);
    if (!content_is_valid || !body)
    {
        if (action->host->logging.debug)
        {
            action->host->logging.debug("pagedownloader: invalid HTTP response from %s", action->ip);
        }
        finish_action(action, HOST_PLUGIN_ACTION_ERROR_OCCURRED);
        return;
    }
    size_t body_length = length - header_length;
    size_t status_line_length = 0;
    while (status_line_length < length && status_line_length < 80 && response[status_line_length] != '\r' && response[status_line_length] != '\n')
    {
        status_line_length++;
    }

    if (action->host->logging.info)
    {
        action->host->logging.info("pagedownloader: downloaded %zu page bytes from %s://%s/ at %s (%.*s)", body_length, action->plain_fallback || action->port == 80 ? "http" : "https", PAGE_HOSTNAME[0] ? PAGE_HOSTNAME : action->ip, action->ip, (int)status_line_length, response);
    }
    if (body_length && action->host->logging.debug)
    {
        int preview_length = (int)(body_length < PAGE_PREVIEW_LENGTH ?
                                   body_length : PAGE_PREVIEW_LENGTH);
        action->host->logging.debug("pagedownloader: response preview: %.*s", preview_length, body);
    }
    finish_action(action, HOST_PLUGIN_ACTION_SUCCESS);
}

static void on_request_written(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                               int uv_status, const void *data, size_t length,
                               void *userdata)
{
    (void)tcp;
    (void)uv_status;
    (void)data;
    (void)length;
    page_action_t *action = userdata;
    if (status != CORE_UVTCP_OK)
    {
        fail_action(action, "request write", status);
        return;
    }

    status = action->host->uv_tcp.read(action->tcp, CORE_UVTCP_READ_ALL, 0, PAGE_DOWNLOAD_TIMEOUT_MS, on_response, action);
    if (status != CORE_UVTCP_OK)
    {
        fail_action(action, "response read", status);
    }
}

static void on_connected(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                         int uv_status, const void *data, size_t length,
                         void *userdata);

static int fallback_to_plain_http(page_action_t *action)
{
    if (action->port == 80 || action->plain_fallback)
    {
        return 0;
    }

    action->plain_fallback = 1;
    if (action->host->logging.debug)
    {
        action->host->logging.debug("pagedownloader: TLS failed for %s:%u; retrying with plain HTTP", action->ip, action->port);
    }
    if (action->tcp)
    {
        action->host->uv_tcp.close(action->tcp);
        action->tcp = NULL;
    }

    core_uvtcp_status_t status = action->host->uv_tcp.connect(action->host->core.get_uv_loop(action->host->core_context), action->ip, action->port, PAGE_DOWNLOAD_TIMEOUT_MS, on_connected, action, &action->tcp);
    if (status != CORE_UVTCP_OK)
    {
        fail_action(action, "plain HTTP fallback connect", status);
        return -1;
    }
    return 1;
}

static void on_transport_ready(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                               int uv_status, const void *data, size_t length,
                               void *userdata)
{
    (void)tcp;
    (void)uv_status;
    (void)data;
    (void)length;
    page_action_t *action = userdata;
    if (status != CORE_UVTCP_OK)
    {
        if (fallback_to_plain_http(action))
        {
            return;
        }
        fail_action(action, action->port == 80 ? "HTTP connection" : "TLS handshake", status);
        return;
    }

    char request[256];
    const char *hostname = PAGE_HOSTNAME[0] ? PAGE_HOSTNAME : action->ip;
    int request_length = snprintf(request, sizeof(request), "GET %s HTTP/1.1\r\nHost: %s\r\n" "User-Agent: sqwidward-pagedownloader/1\r\n" "Connection: close\r\n\r\n", URL_HTTP_PATH, hostname);
    if (request_length < 0 || (size_t)request_length >= sizeof(request))
    {
        fail_action(action, "request formatting", CORE_UVTCP_INVALID_ARGUMENT);
        return;
    }

    status = action->host->uv_tcp.write(action->tcp, request, (size_t)request_length, PAGE_DOWNLOAD_TIMEOUT_MS, on_request_written, action);
    if (status != CORE_UVTCP_OK)
    {
        fail_action(action, "request write", status);
    }
}

static void on_connected(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                         int uv_status, const void *data, size_t length,
                         void *userdata)
{
    (void)tcp;
    (void)uv_status;
    (void)data;
    (void)length;
    page_action_t *action = userdata;
    if (status != CORE_UVTCP_OK)
    {
        fail_action(action, "connect", status);
        return;
    }

    if (action->port != 80 && !action->plain_fallback)
    {
        const char *hostname = PAGE_HOSTNAME[0] ? PAGE_HOSTNAME : action->ip;
        status = action->host->uv_tcp.start_tls(action->tcp, hostname, 0, PAGE_DOWNLOAD_TIMEOUT_MS, on_transport_ready, action);
        if (status != CORE_UVTCP_OK)
        {
            if (!fallback_to_plain_http(action))
            {
                fail_action(action, "TLS handshake", status);
            }
        }
    }
    else
    {
        on_transport_ready(action->tcp, CORE_UVTCP_OK, 0, NULL, 0, action);
    }
}

static int pagedownloader_init(const host_plugin_api_t *host,
                               void **plugin_state)
{
    if (!host || !plugin_state || host->abi_version != HOST_PLUGIN_ABI_VERSION || host->struct_size < sizeof(*host) || !host->core.get_uv_loop || !host->uv_tcp.connect || !host->uv_tcp.start_tls || !host->uv_tcp.write || !host->uv_tcp.read || !host->uv_tcp.close || !host->uv_tcp.status_string)
    {
        return 0;
    }

    pagedownloader_t *state = malloc(sizeof(*state));
    if (!state)
    {
        return 0;
    }
    state->host = host;
    *plugin_state = state;
    return 1;
}

static int pagedownloader_portrule(void *plugin_state, uint16_t port)
{
    (void)plugin_state;
    return port == 80 || port == 443;
}

static int pagedownloader_action(void *plugin_state, uint32_t ip,
                                 uint16_t port, plugin_action_done_fn done,
                                 void *done_context)
{
    pagedownloader_t *plugin = plugin_state;
    if (!plugin || !done || (port != 80 && port != 443))
    {
        return 0;
    }

    char ip_text[16];
    if (uv_inet_ntop(AF_INET, &ip, ip_text, sizeof(ip_text)) < 0)
    {
        return 0;
    }

    page_action_t *action = calloc(1, sizeof(*action));
    if (!action)
    {
        return 0;
    }
    action->host = plugin->host;
    action->done = done;
    action->done_context = done_context;
    snprintf(action->ip, sizeof(action->ip), "%s", ip_text);
    action->port = port;

    core_uvtcp_status_t status = action->host->uv_tcp.connect(action->host->core.get_uv_loop(action->host->core_context), action->ip, port, PAGE_DOWNLOAD_TIMEOUT_MS, on_connected, action, &action->tcp);
    if (status != CORE_UVTCP_OK)
    {
        if (action->host->logging.debug)
        {
            action->host->logging.debug("pagedownloader: could not start connection to %s: %s", action->ip, action->host->uv_tcp.status_string(status));
        }
        free(action);
        return 0;
    }
    return 1;
}

static void pagedownloader_close(void *plugin_state)
{
    free(plugin_state);
}

static const plugin_vtable_t pagedownloader_vtable = {
    .abi_version = PLUGIN_VTABLE_ABI_VERSION,
    .struct_size = sizeof(plugin_vtable_t),
    .name = "pagedownloader",
    .init = pagedownloader_init,
    .portrule = pagedownloader_portrule,
    .action = pagedownloader_action,
    .close = pagedownloader_close,
};

const plugin_vtable_t *sqwidward_plugin_v1(void)
{
    return &pagedownloader_vtable;
}
