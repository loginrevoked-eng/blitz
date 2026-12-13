#include "mgmtpnl.h"

#include <stdio.h>
#include <string.h>

void http_server_init(http_server_t *srv)
{
    srv->route_count = 0;
}

int add_route(http_server_t *srv, const char *path, http_route_fn fn, void *user_data)
{
    if (srv->route_count >= MGMT_MAX_ROUTES)
        return -1;

    http_route_t *r = &srv->routes[srv->route_count++];
    snprintf(r->path, sizeof r->path, "%s", path);
    r->fn = fn;
    r->user_data = user_data;
    return 0;
}

enum MHD_Result dispatch(http_server_t *srv, http_request_t *req)
{
    for (int i = 0; i < srv->route_count; i++) {
        if (strcmp(srv->routes[i].path, req->url) == 0)
            return srv->routes[i].fn(req, srv->routes[i].user_data);
    }

    static const char msg[] = "not found\n";
    struct MHD_Response *res = MHD_create_response_from_buffer(
        sizeof msg - 1, (void *)msg, MHD_RESPMEM_PERSISTENT);
    if (!res)
        return MHD_NO;

    enum MHD_Result ret = MHD_queue_response(req->conn, MHD_HTTP_NOT_FOUND, res);
    MHD_destroy_response(res);
    return ret;
}

int mgmt_panel_init(mgmt_panel_t *panel, const char *db_path)
{
    if (db_open(&panel->db, db_path) != 0)
        return -1;

    if (fetcher_create_table(&panel->db) != 0) {
        db_close(&panel->db);
        return -1;
    }

    proto_handler_init(&panel->handler, &panel->db);
    fetcher_loop_start(&panel->loop, &panel->handler, &panel->db);
    http_server_init(&panel->server);
    return 0;
}

void mgmt_panel_shutdown(mgmt_panel_t *panel)
{
    fetcher_loop_stop(&panel->loop);
    db_close(&panel->db);
}