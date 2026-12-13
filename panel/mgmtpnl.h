#ifndef MGMTPNL_H
#define MGMTPNL_H

#include <microhttpd.h>
#include <stddef.h>

#include "db.h"
#include "proto_handler.h"
#include "fetcher.h"

#define MGMT_MAX_ROUTES 32

/* --- tiny routing layer ---------------------------------------------- */

/* One already-fully-received request, handed to a route's fn. body is
 * always non-NULL and NUL-terminated (empty string if there was none). */
typedef struct {
    struct MHD_Connection *conn;
    const char *method;
    const char *url;
    const char *body;
    size_t body_len;
} http_request_t;

/* A route decides for itself which method(s) it accepts (via
 * req->method) and replies accordingly -- add_route takes no method, so
 * one route can serve GET and POST differently if it wants to. */
typedef enum MHD_Result (*http_route_fn)(http_request_t *req, void *user_data);

typedef struct {
    char path[128];
    http_route_fn fn;
    void *user_data;
} http_route_t;

typedef struct {
    http_route_t routes[MGMT_MAX_ROUTES];
    int route_count;
} http_server_t;

void http_server_init(http_server_t *srv);

/* Registers fn for exact-match `path`. user_data is passed back to fn
 * unchanged on every call (ownership/lifetime stay with the caller).
 * Returns 0 on success, -1 if the route table is full. */
int add_route(http_server_t *srv, const char *path, http_route_fn fn, void *user_data);

/* Finds the route matching req->url and calls it. If none matches,
 * queues a 404 itself and returns that -- callers need no fallback. */
enum MHD_Result dispatch(http_server_t *srv, http_request_t *req);

/* --- management panel: the process's long-lived state ----------------- */

typedef struct {
    SqliteDB db;
    ProtoHandler handler;
    FetcherLoop loop;
    http_server_t server;
} mgmt_panel_t;

/* Opens the db at db_path, creates fetcher's `tasks` table, inits the
 * proto handler, starts the fetcher's background poll loop, and inits
 * the (empty) route table. Routes still need to be added by the caller
 * afterwards. Returns 0 on success. On failure the db is closed again
 * before returning, so the caller must NOT call mgmt_panel_shutdown()
 * in that case -- only once this has returned 0. */
int mgmt_panel_init(mgmt_panel_t *panel, const char *db_path);

/* Stops the fetcher loop and closes the db. Only call this after a
 * successful mgmt_panel_init(). */
void mgmt_panel_shutdown(mgmt_panel_t *panel);

#endif