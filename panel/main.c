#include <microhttpd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deser.h"
#include "proto.h"
#include "proto_handler.h"
#include "fetcher.h"
#include "mgmtpnl.h"
#include "server.h"
#include <pthread.h>

#define HTTP_PORT 8080
#define TCP_HOST "127.0.0.1"
#define TCP_PORT 5000
#define MAX_BODY 4096
#define INDEX_PATH "index.html"

struct body {
    char data[MAX_BODY + 1]; /* +1 keeps it NUL-terminated */
    size_t len;
    int too_large;
};

static mgmt_panel_t g_panel;

static enum MHD_Result reply(struct MHD_Connection *conn, unsigned int status,
                             const char *type, const void *data, size_t len)
{
    struct MHD_Response *res =
        MHD_create_response_from_buffer(len, (void *)data, MHD_RESPMEM_MUST_COPY);
    if (!res)
        return MHD_NO;

    MHD_add_response_header(res, MHD_HTTP_HEADER_CONTENT_TYPE, type);
    enum MHD_Result ret = MHD_queue_response(conn, status, res);
    MHD_destroy_response(res);
    return ret;
}

static enum MHD_Result reply_text(struct MHD_Connection *conn,
                                  unsigned int status, const char *text)
{
    return reply(conn, status, "text/plain", text, strlen(text));
}

/* Takes ownership of the writer's buffer. */
static enum MHD_Result reply_json(struct MHD_Connection *conn,
                                  unsigned int status, Writer *w)
{
    char *json = writer_take(w);
    if (!json)
        return MHD_NO;

    enum MHD_Result ret =
        reply(conn, status, "application/json", json, strlen(json));
    free(json);
    return ret;
}

static enum MHD_Result reply_error(struct MHD_Connection *conn,
                                   unsigned int status, const char *msg)
{
    Writer w;
    writer_init(&w);
    w_obj_begin(&w);
    w_key(&w, "error");
    w_str(&w, msg);
    w_obj_end(&w);
    return reply_json(conn, status, &w);
}

/* Expects {"message": "..."} */
static enum MHD_Result handle_echo(struct MHD_Connection *conn,
                                   const char *body)
{
    Doc doc;
    char message[1024];

    DeserStatus st = doc_parse(&doc, body);
    if (st == DESER_OK) /* token 0 is the root object */
        st = doc_get_str(&doc, 0, "message", message, sizeof message);
    if (st != DESER_OK)
        return reply_error(conn, MHD_HTTP_BAD_REQUEST, deser_status_str(st));

    Writer w;
    writer_init(&w);
    w_obj_begin(&w);
    w_key(&w, "message");
    w_str(&w, message);
    w_obj_end(&w);
    return reply_json(conn, MHD_HTTP_OK, &w);
}

/* Copies the raw text of a JSMN_STRING token. doc_*() in deser.h has no
 * by-index string accessor (only by-key-in-object), so this reaches into
 * Doc's own public fields -- it's a plain struct, not an opaque handle.
 * No unescaping: control characters / \uXXXX / etc. are passed through
 * verbatim. Returns 0 on success. */
static int tok_str(const Doc *doc, int tok, char *out, size_t out_size)
{
    if (tok < 0 || tok >= doc->token_count)
        return -1;
    if (doc->tokens[tok].type != JSMN_STRING)
        return -1;

    int start = doc->tokens[tok].start;
    int end = doc->tokens[tok].end;
    size_t len = (size_t)(end - start);
    if (len + 1 > out_size)
        return -1;

    memcpy(out, doc->json + start, len);
    out[len] = '\0';
    return 0;
}

static enum MHD_Result handle_put_new_plug(struct MHD_Connection *conn,
                                           const char *body)
{
    Doc doc;
    char identity[128];
    PluggableTask task;
    memset(&task, 0, sizeof task);

    DeserStatus st = doc_parse(&doc, body);
    if (st == DESER_OK)
        st = doc_get_str(&doc, 0, "identity", identity, sizeof identity);
    if (st == DESER_OK)
        st = doc_get_str(&doc, 0, "plugin_name", task.plugin_name, sizeof task.plugin_name);
    if (st == DESER_OK)
        st = doc_get_str(&doc, 0, "plugin_url", task.plugin_url, sizeof task.plugin_url);
    if (st == DESER_OK)
        st = doc_get_str(&doc, 0, "plugin_entry", task.plugin_entry, sizeof task.plugin_entry);
    if (st != DESER_OK)
        return reply_error(conn, MHD_HTTP_BAD_REQUEST, deser_status_str(st));

    /* plugin_arguments is optional; absence is not an error. */
    int args_tok = doc_get_field_tok(&doc, 0, "plugin_arguments");
    if (args_tok >= 0) {
        int n = doc_array_len(&doc, args_tok);
        if (n < 0 || n > 32) {
            return reply_error(conn, MHD_HTTP_BAD_REQUEST,
                               n < 0 ? "plugin_arguments is not an array"
                                     : "plugin_arguments has too many items");
        }
        for (int i = 0; i < n; i++) {
            int item_tok = doc_array_item_tok(&doc, args_tok, i);
            char buf[256];
            if (tok_str(&doc, item_tok, buf, sizeof buf) != 0) {
                for (int j = 0; j < i; j++)
                    free(task.plugin_arguments[j]);
                return reply_error(conn, MHD_HTTP_BAD_REQUEST,
                                   "plugin_arguments must be strings");
            }
            task.plugin_arguments[i] = strdup(buf);
            if (!task.plugin_arguments[i]) {
                for (int j = 0; j < i; j++)
                    free(task.plugin_arguments[j]);
                return reply_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "out of memory");
            }
        }
        task.plugin_arguments_count = n;
    }

    /* fetcher_enqueue_task() only takes ownership of plugin_arguments on
     * success; free them ourselves on every failure path. */
    FetchStatus fst = fetcher_enqueue_task(&g_panel.handler, identity, &task);
    if (fst != FETCH_OK) {
        for (int j = 0; j < task.plugin_arguments_count; j++)
            free(task.plugin_arguments[j]);
        unsigned int code = (fst == FETCH_ERR_TOO_MANY_CLIENTS) ? 503
                           : (fst == FETCH_ERR_QUEUE_FULL) ? 429
                           : MHD_HTTP_INTERNAL_SERVER_ERROR;
        return reply_error(conn, code, fetch_status_str(fst));
    }

    Writer w;
    writer_init(&w);
    w_obj_begin(&w);
    w_key(&w, "status");
    w_str(&w, "queued");
    w_key(&w, "pending");
    w_num(&w, fetcher_pending_count(&g_panel.handler, identity));
    w_obj_end(&w);
    return reply_json(conn, MHD_HTTP_OK, &w);
}

/* Fully DB-agnostic: goes through db_query_rows() only, so this neither
 * calls sqlite3_*() nor assumes the `tasks` table's column names/types. */
static enum MHD_Result handle_read_all_plugs(struct MHD_Connection *conn)
{
    DbRowSet rows;
    if (db_query_rows(&g_panel.db, "tasks", &rows) != 0)
        return reply_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "db read failed");

    Writer w;
    writer_init(&w);
    w_arr_begin(&w);

    for (int i = 0; i < rows.row_count; i++) {
        const DbRow *row = &rows.rows[i];
        w_obj_begin(&w);
        for (int j = 0; j < row->field_count; j++) {
            w_key(&w, row->fields[j].name);
            w_str(&w, row->fields[j].value);
        }
        w_obj_end(&w);
    }
    db_rowset_free(&rows);

    w_arr_end(&w);
    return reply_json(conn, MHD_HTTP_OK, &w);
}

/* Same DB-agnostic approach as handle_read_all_plugs, just pointed at the
 * agents table. proto_handler.c calls the table "newbies" internally
 * (see proto_handler_init) -- that's its name, not a typo here. */
static enum MHD_Result handle_read_all_agents(struct MHD_Connection *conn)
{
    DbRowSet rows;
    if (db_query_rows(&g_panel.db, "newbies", &rows) != 0)
        return reply_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "db read failed");

    Writer w;
    writer_init(&w);
    w_arr_begin(&w);

    for (int i = 0; i < rows.row_count; i++) {
        const DbRow *row = &rows.rows[i];
        w_obj_begin(&w);
        for (int j = 0; j < row->field_count; j++) {
            w_key(&w, row->fields[j].name);
            w_str(&w, row->fields[j].value);
        }
        w_obj_end(&w);
    }
    db_rowset_free(&rows);

    w_arr_end(&w);
    return reply_json(conn, MHD_HTTP_OK, &w);
}

/* Reads a whole file into a malloc'd, NUL-terminated buffer.
 * Returns NULL on any failure. Caller frees. */
static char *read_file(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }

    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }

    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (n != (size_t)sz) {
        free(buf);
        return NULL;
    }

    buf[n] = '\0';
    *len_out = n;
    return buf;
}

/* --- route adapters: wrap the handle_*() logic above to match
 * http_route_fn's signature ------------------------------------------ */

static enum MHD_Result route_index(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_GET) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use GET\n");

    size_t len;
    char *html = read_file(INDEX_PATH, &len);
    if (!html)
        return reply_text(req->conn, MHD_HTTP_NOT_FOUND, "index.html not found\n");

    enum MHD_Result ret =
        reply(req->conn, MHD_HTTP_OK, "text/html; charset=utf-8", html, len);
    free(html);
    return ret;
}

static enum MHD_Result route_health(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_GET) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use GET\n");

    const char *json = "{\"status\":\"ok\"}\n";
    return reply(req->conn, MHD_HTTP_OK, "application/json", json, strlen(json));
}

static enum MHD_Result route_put_new_plug(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_POST) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use POST\n");
    return handle_put_new_plug(req->conn, req->body);
}

static enum MHD_Result route_read_all_plugs(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_GET) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use GET\n");
    return handle_read_all_plugs(req->conn);
}

static enum MHD_Result route_agents(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_GET) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use GET\n");
    return handle_read_all_agents(req->conn);
}

static enum MHD_Result route_echo(http_request_t *req, void *ud)
{
    (void)ud;
    if (strcmp(req->method, MHD_HTTP_METHOD_POST) != 0)
        return reply_text(req->conn, MHD_HTTP_METHOD_NOT_ALLOWED, "use POST\n");
    return handle_echo(req->conn, req->body);
}

static enum MHD_Result handler(void *cls, struct MHD_Connection *conn,
                               const char *url, const char *method,
                               const char *version, const char *upload_data,
                               size_t *upload_data_size, void **req_cls)
{
    (void)cls;
    (void)version;

    /* First call: headers only. Set up per-request state. */
    if (*req_cls == NULL) {
        *req_cls = calloc(1, sizeof(struct body));
        return *req_cls ? MHD_YES : MHD_NO;
    }

    struct body *b = *req_cls;

    /* Middle calls: collect the upload. */
    if (*upload_data_size > 0) {
        if (!b->too_large && *upload_data_size <= MAX_BODY - b->len) {
            memcpy(b->data + b->len, upload_data, *upload_data_size);
            b->len += *upload_data_size;
        } else {
            b->too_large = 1;
        }
        *upload_data_size = 0;
        return MHD_YES;
    }

    /* Final call: dispatch. A body too large to buffer is rejected for
     * every route uniformly, rather than each route checking it itself. */
    if (b->too_large)
        return reply_text(conn, 413, "body too large\n");

    http_request_t req = {
        .conn = conn,
        .method = method,
        .url = url,
        .body = b->data,
        .body_len = b->len,
    };
    return dispatch(&g_panel.server, &req);
}

static void request_done(void *cls, struct MHD_Connection *conn,
                         void **req_cls, enum MHD_RequestTerminationCode toe)
{
    (void)cls;
    (void)conn;
    (void)toe;

    free(*req_cls);
    *req_cls = NULL;
}

/* --- TCP (line-based proto) side, running alongside the HTTP side --- */

typedef union {
    PingPong ping_pong;
    RegisterAcknowledge register_ack;
    PlugPollResponse plug_poll_response;
} ReplyBody;

static void on_bind(TcpServer *server, const Address *addr)
{
    (void)server;
    char s[80];
    address_to_string(addr, s, sizeof(s));
    printf("TCP listening on %s\n", s);
}

static void on_disconnect(TcpServer *server, const Address *addr)
{
    (void)server;
    char s[80];
    address_to_string(addr, s, sizeof(s));
    printf("Disconnected %s\n", s);
}

static void on_close(TcpServer *server)
{
    (void)server;
    printf("TCP server closed\n");
}

static void on_connect(TcpServer *server, int conn_fd, const Address *addr, void *user_data)
{
    (void)server;
    ProtoHandler *handler = (ProtoHandler *)user_data;

    char addr_str[80];
    address_to_string(addr, addr_str, sizeof(addr_str));
    printf("Connected by %s\n", addr_str);

    ReadBuf buf;
    readbuf_init(&buf);

    while (1) {
        char *line = NULL;
        TcpStatus status = tcp_read_line(&buf, conn_fd, &line);
        if (status == TCP_ERR_CONNECTION_CLOSED)
            break;

        ProtoMessage msg;
        ProtoStatus pstatus = proto_decode_line(line, &msg);
        free(line);

        if (pstatus != PROTO_OK) {
            fprintf(stderr, "%s: protocol error: %s\n", addr_str, proto_status_str(pstatus));
            continue;
        }

        printf("%s: %s\n", addr_str, message_type_to_str(msg.type));

        MessageType reply_type;
        ReplyBody reply_body;

        if (proto_handler_dispatch(handler, &msg, &reply_type, &reply_body) == 0) {
            char *reply_json = proto_encode(reply_type, &reply_body);
            tcp_send_line(conn_fd, reply_json);
            free(reply_json);
        }
    }

    readbuf_free(&buf);
}

/* tcp_server_start() blocks in its accept loop, so it runs on its own
 * thread; the HTTP daemon already backgrounds itself with
 * MHD_USE_INTERNAL_POLLING_THREAD, so it needs no thread of its own. */
static void *tcp_server_thread_main(void *arg)
{
    TcpServer *srv = arg;
    TcpStatus st = tcp_server_start(srv);
    if (st != TCP_OK)
        fprintf(stderr, "TCP server exited: %s\n", tcp_status_str(st));
    return NULL;
}

int main(void)
{
    if (mgmt_panel_init(&g_panel, "fetcher.db") != 0) {
        fprintf(stderr, "failed to init management panel\n");
        return 1;
    }

    add_route(&g_panel.server, "/health", route_health, NULL);
    add_route(&g_panel.server, "/putNewPlug", route_put_new_plug, NULL);
    add_route(&g_panel.server, "/readAllPlugs", route_read_all_plugs, NULL);
    add_route(&g_panel.server, "/agents", route_agents, NULL);
    add_route(&g_panel.server, "/echo", route_echo, NULL);
    /* Registered last: if dispatch() ever does prefix matching, "/" won't
     * shadow the routes above. */
    add_route(&g_panel.server, "/", route_index, NULL);

    struct MHD_Daemon *daemon = MHD_start_daemon(
        MHD_USE_INTERNAL_POLLING_THREAD, HTTP_PORT,
        NULL, NULL,
        &handler, NULL,
        MHD_OPTION_NOTIFY_COMPLETED, &request_done, NULL,
        MHD_OPTION_END);

    if (!daemon) {
        fprintf(stderr, "failed to start HTTP server on port %d\n", HTTP_PORT);
        mgmt_panel_shutdown(&g_panel);
        return 1;
    }

    /* Independent host/port from the HTTP side -- change either here to
     * put the two servers on different hosts, or just TCP_PORT to keep
     * them on the same host with different ports. */
    Address tcp_addr = { .host = TCP_HOST, .port = TCP_PORT };

    ServerCallbacks tcp_callbacks = {
        .on_sock_create = NULL,
        .on_bind = on_bind,
        .on_connect = on_connect,
        .on_disconnect = on_disconnect,
        .on_close = on_close,
    };

    TcpServer tcp_server;
    tcp_server_init(&tcp_server, tcp_addr, tcp_callbacks, &g_panel.handler);

    pthread_t tcp_thread;
    if (pthread_create(&tcp_thread, NULL, tcp_server_thread_main, &tcp_server) != 0) {
        fprintf(stderr, "failed to start TCP server thread\n");
        MHD_stop_daemon(daemon);
        mgmt_panel_shutdown(&g_panel);
        return 1;
    }

    printf("HTTP listening on http://localhost:%d (Enter to quit)\n", HTTP_PORT);
    getchar();

    /* Closing the listening socket breaks tcp_server_start()'s blocked
     * accept() out of its loop so the thread can be joined. */
    tcp_server_close(&tcp_server);
    pthread_join(tcp_thread, NULL);

    MHD_stop_daemon(daemon);
    mgmt_panel_shutdown(&g_panel);
    return 0;
}