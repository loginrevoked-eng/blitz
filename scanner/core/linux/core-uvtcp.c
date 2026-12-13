#include "core-uvtcp.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#define CORE_UVTCP_READ_CHUNK (64u * 1024u)
#define CORE_UVTCP_MAX_READ   (16u * 1024u * 1024u)

enum { OP_NONE, OP_CONNECT, OP_READ, OP_WRITE, OP_TLS };

typedef struct core_uvtcp_write_req core_uvtcp_write_req_t;

struct core_uvtcp {
    uv_tcp_t stream;
    uv_connect_t connect_req;
    uv_timer_t timer;
    unsigned refs;
    int closing;
    int connected;
    int op;
    int read_started;
    int alloc_failed;
    unsigned timeout_ms;
    core_uvtcp_callback callback;
    void *userdata;

    core_uvtcp_read_mode_t read_mode;
    size_t read_want;
    char *read_buf;
    size_t read_len;
    size_t read_cap;

    SSL *ssl;
    BIO *tls_rbio;
    BIO *tls_wbio;
    int tls_handshake_done;
    int tls_write_done;
    int tls_net_pending;
    char *tls_write_buf;
    size_t tls_write_len;
    size_t tls_write_off;
};

struct core_uvtcp_write_req {
    uv_write_t req;
    core_uvtcp_t *tcp;
    size_t len;
    char data[];
};

static SSL_CTX *client_context;

const char *core_uvtcp_status_string(core_uvtcp_status_t status)
{
    switch (status) {
    case CORE_UVTCP_OK:              return "success";
    case CORE_UVTCP_EOF:             return "end of file";
    case CORE_UVTCP_TIMEOUT:         return "timeout";
    case CORE_UVTCP_UV_ERROR:        return "libuv error";
    case CORE_UVTCP_INVALID_ADDRESS: return "invalid IP address";
    case CORE_UVTCP_NOMEM:           return "out of memory";
    case CORE_UVTCP_BUSY:            return "another operation is pending";
    case CORE_UVTCP_CLOSED:          return "connection is closed";
    case CORE_UVTCP_TLS_ERROR:       return "TLS error";
    case CORE_UVTCP_TOO_BIG:         return "read exceeds the size limit";
    case CORE_UVTCP_INVALID_ARGUMENT:return "invalid argument";
    }
    return "unknown TCP error";
}

static void tcp_unref(core_uvtcp_t *tcp)
{
    if (--tcp->refs != 0) return;
    if (tcp->ssl) SSL_free(tcp->ssl);
    free(tcp->tls_write_buf);
    free(tcp->read_buf);
    free(tcp);
}

static void on_handle_closed(uv_handle_t *handle)
{
    tcp_unref(handle->data);
}

static void read_stop(core_uvtcp_t *tcp)
{
    if (!tcp->read_started) return;
    uv_read_stop((uv_stream_t *)&tcp->stream);
    tcp->read_started = 0;
}

static void finish_op(core_uvtcp_t *tcp, core_uvtcp_status_t status,
                      int uv_status, int include_read_data)
{
    core_uvtcp_callback callback = tcp->callback;
    void *userdata = tcp->userdata;
    int was_read = tcp->op == OP_READ;
    tcp->callback = NULL;
    tcp->userdata = NULL;
    tcp->op = OP_NONE;
    uv_timer_stop(&tcp->timer);
    if (was_read) read_stop(tcp);

    if (callback) {
        const void *data = was_read && include_read_data ? tcp->read_buf : NULL;
        size_t length = data ? tcp->read_len : 0;
        callback(tcp, status, uv_status, data, length, userdata);
    }
    if (was_read) tcp->read_len = 0;
}

static void tcp_begin_close(core_uvtcp_t *tcp)
{
    if (tcp->closing) return;
    tcp->closing = 1;
    read_stop(tcp);
    if (tcp->op != OP_NONE)
        finish_op(tcp, CORE_UVTCP_CLOSED, 0, tcp->op == OP_READ);
    uv_timer_stop(&tcp->timer);
    uv_close((uv_handle_t *)&tcp->timer, on_handle_closed);
    uv_close((uv_handle_t *)&tcp->stream, on_handle_closed);
}

void core_uvtcp_close(core_uvtcp_t *tcp)
{
    if (tcp) tcp_begin_close(tcp);
}

static int append_read_data(core_uvtcp_t *tcp, const char *data, size_t len)
{
    if (len > CORE_UVTCP_MAX_READ - tcp->read_len) return 0;
    size_t need = tcp->read_len + len;
    if (need > tcp->read_cap) {
        size_t cap = tcp->read_cap ? tcp->read_cap : CORE_UVTCP_READ_CHUNK;
        while (cap < need) {
            if (cap > CORE_UVTCP_MAX_READ / 2) {
                cap = CORE_UVTCP_MAX_READ;
                break;
            }
            cap *= 2;
        }
        char *buf = realloc(tcp->read_buf, cap);
        if (!buf) return -1;
        tcp->read_buf = buf;
        tcp->read_cap = cap;
    }
    memcpy(tcp->read_buf + tcp->read_len, data, len);
    tcp->read_len += len;
    return 1;
}

static int read_complete(const core_uvtcp_t *tcp)
{
    return tcp->read_mode == CORE_UVTCP_READ_ANY ? tcp->read_len != 0 :
           tcp->read_mode == CORE_UVTCP_READ_EXACT ? tcp->read_len >= tcp->read_want : 0;
}

static void on_timeout(uv_timer_t *timer)
{
    core_uvtcp_t *tcp = timer->data;
    int op = tcp->op;
    finish_op(tcp, CORE_UVTCP_TIMEOUT, 0, op == OP_READ);
    if (op != OP_READ) tcp_begin_close(tcp);
}

static int tcp_arm(core_uvtcp_t *tcp, int op, unsigned timeout_ms,
                   core_uvtcp_callback callback, void *userdata)
{
    tcp->op = op;
    tcp->timeout_ms = timeout_ms;
    tcp->callback = callback;
    tcp->userdata = userdata;
    if (!timeout_ms) return 0;
    return uv_timer_start(&tcp->timer, on_timeout, timeout_ms, 0);
}

static void fail_op(core_uvtcp_t *tcp, core_uvtcp_status_t status, int uv_status,
                    int close_connection)
{
    int was_read = tcp->op == OP_READ;
    finish_op(tcp, status, uv_status, was_read);
    if (close_connection) tcp_begin_close(tcp);
}

static void on_plain_write(uv_write_t *req, int status)
{
    core_uvtcp_write_req_t *write_req = (core_uvtcp_write_req_t *)req;
    core_uvtcp_t *tcp = write_req->tcp;
    free(write_req);
    if (tcp->op == OP_WRITE && !tcp->closing) {
        if (status < 0) fail_op(tcp, CORE_UVTCP_UV_ERROR, status, 1);
        else finish_op(tcp, CORE_UVTCP_OK, 0, 0);
    }
    tcp_unref(tcp);
}

static void tls_drive(core_uvtcp_t *tcp);
static int start_reading(core_uvtcp_t *tcp);

static void on_tls_write(uv_write_t *req, int status)
{
    core_uvtcp_write_req_t *write_req = (core_uvtcp_write_req_t *)req;
    core_uvtcp_t *tcp = write_req->tcp;
    free(write_req);
    tcp->tls_net_pending = 0;
    if (status < 0) {
        if (tcp->op != OP_NONE) fail_op(tcp, CORE_UVTCP_UV_ERROR, status, 1);
    } else if (!tcp->closing) {
        tls_drive(tcp);
    }
    tcp_unref(tcp);
}

static int tls_flush(core_uvtcp_t *tcp)
{
    if (tcp->tls_net_pending || !tcp->tls_wbio ||
        BIO_ctrl_pending(tcp->tls_wbio) == 0) return 0;

    size_t pending = (size_t)BIO_ctrl_pending(tcp->tls_wbio);
    if (pending > CORE_UVTCP_READ_CHUNK) pending = CORE_UVTCP_READ_CHUNK;
    core_uvtcp_write_req_t *write_req = malloc(sizeof(*write_req) + pending);
    if (!write_req) return UV_ENOMEM;
    int count = BIO_read(tcp->tls_wbio, write_req->data, (int)pending);
    if (count <= 0) {
        free(write_req);
        return UV_EPROTO;
    }

    write_req->tcp = tcp;
    write_req->len = (size_t)count;
    uv_buf_t buf = uv_buf_init(write_req->data, (unsigned int)count);
    tcp->tls_net_pending = 1;
    tcp->refs++;
    int rc = uv_write(&write_req->req, (uv_stream_t *)&tcp->stream,
                      &buf, 1, on_tls_write);
    if (rc < 0) {
        tcp->tls_net_pending = 0;
        tcp_unref(tcp);
        free(write_req);
        return rc;
    }
    return 0;
}

static void tls_fail(core_uvtcp_t *tcp)
{
    if (tcp->op != OP_NONE) fail_op(tcp, CORE_UVTCP_TLS_ERROR, 0, 1);
    else tcp_begin_close(tcp);
}

static void tls_drive(core_uvtcp_t *tcp)
{
    if (tcp->closing || !tcp->ssl || tcp->op == OP_NONE) return;
    if (!tcp->tls_net_pending && BIO_ctrl_pending(tcp->tls_wbio) != 0) {
        if (tls_flush(tcp) < 0) { tls_fail(tcp); return; }
        if (tcp->tls_net_pending) return;
    }

    if (tcp->op == OP_TLS) {
        if (!tcp->tls_handshake_done) {
            int rc = SSL_do_handshake(tcp->ssl);
            if (tls_flush(tcp) < 0) { tls_fail(tcp); return; }
            if (rc == 1) tcp->tls_handshake_done = 1;
            else {
                int err = SSL_get_error(tcp->ssl, rc);
                if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) return;
                tls_fail(tcp);
                return;
            }
        }
        if (tcp->tls_handshake_done && !tcp->tls_net_pending &&
            BIO_ctrl_pending(tcp->tls_wbio) == 0) {
            read_stop(tcp);
            finish_op(tcp, CORE_UVTCP_OK, 0, 0);
        }
        return;
    }

    if (tcp->op == OP_WRITE) {
        while (tcp->tls_write_off < tcp->tls_write_len) {
            size_t written = 0;
            int rc = SSL_write_ex(tcp->ssl,
                                  tcp->tls_write_buf + tcp->tls_write_off,
                                  tcp->tls_write_len - tcp->tls_write_off,
                                  &written);
            if (written) tcp->tls_write_off += written;
            if (tls_flush(tcp) < 0) { tls_fail(tcp); return; }
            if (rc == 1) continue;
            int err = SSL_get_error(tcp->ssl, rc);
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                if (err == SSL_ERROR_WANT_READ && start_reading(tcp) < 0)
                    tls_fail(tcp);
                return;
            }
            tls_fail(tcp);
            return;
        }
        tcp->tls_write_done = 1;
        if (!tcp->tls_net_pending && BIO_ctrl_pending(tcp->tls_wbio) == 0) {
            free(tcp->tls_write_buf);
            tcp->tls_write_buf = NULL;
            tcp->tls_write_len = tcp->tls_write_off = 0;
            tcp->tls_write_done = 0;
            read_stop(tcp);
            finish_op(tcp, CORE_UVTCP_OK, 0, 0);
        }
        return;
    }

    if (tcp->op == OP_READ) {
        for (;;) {
            char plain[CORE_UVTCP_READ_CHUNK];
            size_t got = 0;
            size_t capacity = sizeof(plain);
            if (tcp->read_mode == CORE_UVTCP_READ_EXACT &&
                tcp->read_want - tcp->read_len < capacity)
                capacity = tcp->read_want - tcp->read_len;
            int rc = SSL_read_ex(tcp->ssl, plain, capacity, &got);
            if (rc == 1 && got) {
                int appended = append_read_data(tcp, plain, got);
                if (appended <= 0) {
                    fail_op(tcp, appended ? CORE_UVTCP_NOMEM : CORE_UVTCP_TOO_BIG,
                            0, 0);
                    return;
                }
                if (read_complete(tcp)) {
                    finish_op(tcp, CORE_UVTCP_OK, 0, 1);
                    return;
                }
                continue;
            }
            int err = SSL_get_error(tcp->ssl, rc);
            if (err == SSL_ERROR_ZERO_RETURN) {
                finish_op(tcp, CORE_UVTCP_EOF, 0, 1);
                return;
            }
            if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
                if (tls_flush(tcp) < 0) tls_fail(tcp);
                return;
            }
            tls_fail(tcp);
            return;
        }
    }
}

static void alloc_read(uv_handle_t *handle, size_t suggested, uv_buf_t *buf)
{
    core_uvtcp_t *tcp = handle->data;
    size_t len = suggested;
    if (len == 0 || len > CORE_UVTCP_READ_CHUNK) len = CORE_UVTCP_READ_CHUNK;
    if (tcp->op == OP_READ && tcp->read_mode == CORE_UVTCP_READ_EXACT) {
        size_t remaining = tcp->read_want - tcp->read_len;
        if (remaining < len) len = remaining;
    }
    char *data = malloc(len);
    if (!data) {
        tcp->alloc_failed = 1;
        *buf = uv_buf_init(NULL, 0);
        return;
    }
    *buf = uv_buf_init(data, (unsigned int)len);
}

static void on_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf)
{
    core_uvtcp_t *tcp = stream->data;
    if (nread == 0) {
        free(buf->base);
        if (tcp->alloc_failed) {
            tcp->alloc_failed = 0;
            if (tcp->op != OP_NONE) fail_op(tcp, CORE_UVTCP_NOMEM, 0, 0);
        }
        return;
    }
    if (nread < 0) {
        free(buf->base);
        tcp->read_started = 0;
        if (tcp->op == OP_READ) {
            core_uvtcp_status_t status = tcp->ssl ? CORE_UVTCP_TLS_ERROR :
                (nread == UV_EOF ? CORE_UVTCP_EOF : CORE_UVTCP_UV_ERROR);
            finish_op(tcp, status,
                      status == CORE_UVTCP_UV_ERROR ? (int)nread : 0, 1);
            tcp_begin_close(tcp);
        } else if (tcp->op == OP_TLS || tcp->op == OP_WRITE) {
            fail_op(tcp, CORE_UVTCP_TLS_ERROR, (int)nread, 1);
        } else {
            tcp_begin_close(tcp);
        }
        return;
    }

    if (tcp->ssl) {
        int ok = BIO_write(tcp->tls_rbio, buf->base, (int)nread);
        free(buf->base);
        if (ok != nread) { tls_fail(tcp); return; }
        tls_drive(tcp);
        return;
    }

    int appended = append_read_data(tcp, buf->base, (size_t)nread);
    free(buf->base);
    if (appended <= 0) {
        fail_op(tcp, appended ? CORE_UVTCP_NOMEM : CORE_UVTCP_TOO_BIG, 0, 0);
        return;
    }
    if (tcp->op == OP_READ && read_complete(tcp))
        finish_op(tcp, CORE_UVTCP_OK, 0, 1);
}

static int start_reading(core_uvtcp_t *tcp)
{
    if (tcp->read_started) return 0;
    int rc = uv_read_start((uv_stream_t *)&tcp->stream, alloc_read, on_read);
    if (rc == 0) tcp->read_started = 1;
    return rc;
}

static void on_connect(uv_connect_t *req, int status)
{
    core_uvtcp_t *tcp = req->data;
    if (!tcp->closing && tcp->op == OP_CONNECT) {
        if (status < 0) {
            fail_op(tcp, CORE_UVTCP_UV_ERROR, status, 1);
        } else {
            tcp->connected = 1;
            finish_op(tcp, CORE_UVTCP_OK, 0, 0);
        }
    }
    tcp_unref(tcp);
}

static SSL_CTX *get_client_context(void)
{
    if (client_context) return client_context;
    OPENSSL_init_ssl(0, NULL);
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) return NULL;
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
        SSL_CTX_free(ctx);
        return NULL;
    }
    client_context = ctx;
    return client_context;
}

core_uvtcp_status_t core_uvtcp_connect(uv_loop_t *loop,
                                       const char *ip, uint16_t port,
                                       unsigned timeout_ms,
                                       core_uvtcp_callback callback,
                                       void *userdata,
                                       core_uvtcp_t **out_tcp)
{
    if (out_tcp) *out_tcp = NULL;
    if (!loop || !ip || !callback || !out_tcp) return CORE_UVTCP_INVALID_ARGUMENT;

    struct sockaddr_storage address;
    memset(&address, 0, sizeof(address));
    if (uv_ip4_addr(ip, port, (struct sockaddr_in *)&address) != 0 &&
        uv_ip6_addr(ip, port, (struct sockaddr_in6 *)&address) != 0)
        return CORE_UVTCP_INVALID_ADDRESS;

    core_uvtcp_t *tcp = calloc(1, sizeof(*tcp));
    if (!tcp) return CORE_UVTCP_NOMEM;
    int rc = uv_tcp_init(loop, &tcp->stream);
    if (rc < 0) { free(tcp); return CORE_UVTCP_UV_ERROR; }
    tcp->stream.data = tcp;
    tcp->refs = 1;

    rc = uv_timer_init(loop, &tcp->timer);
    if (rc < 0) {
        uv_close((uv_handle_t *)&tcp->stream, on_handle_closed);
        return CORE_UVTCP_UV_ERROR;
    }
    tcp->timer.data = tcp;
    tcp->refs++;
    tcp->connect_req.data = tcp;
    rc = tcp_arm(tcp, OP_CONNECT, timeout_ms, callback, userdata);
    if (rc < 0) {
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        tcp_begin_close(tcp);
        return CORE_UVTCP_UV_ERROR;
    }
    *out_tcp = tcp;

    tcp->refs++;
    rc = uv_tcp_connect(&tcp->connect_req, &tcp->stream,
                        (const struct sockaddr *)&address, on_connect);
    if (rc < 0) {
        tcp_unref(tcp);
        tcp->callback = NULL;
        tcp->userdata = NULL;
        tcp->op = OP_NONE;
        tcp_begin_close(tcp);
        *out_tcp = NULL;
        return CORE_UVTCP_UV_ERROR;
    }
    return CORE_UVTCP_OK;
}

core_uvtcp_status_t core_uvtcp_read(core_uvtcp_t *tcp,
                                    core_uvtcp_read_mode_t mode,
                                    size_t length, unsigned timeout_ms,
                                    core_uvtcp_callback callback,
                                    void *userdata)
{
    if (!tcp || tcp->closing || !tcp->connected) return CORE_UVTCP_CLOSED;
    if (tcp->op != OP_NONE) return CORE_UVTCP_BUSY;
    if (!callback || mode < CORE_UVTCP_READ_ANY || mode > CORE_UVTCP_READ_ALL ||
        (mode == CORE_UVTCP_READ_EXACT &&
         (length == 0 || length > CORE_UVTCP_MAX_READ)))
        return CORE_UVTCP_INVALID_ARGUMENT;

    tcp->read_mode = mode;
    tcp->read_want = length;
    tcp->read_len = 0;
    if (tcp_arm(tcp, OP_READ, timeout_ms, callback, userdata) < 0) {
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        return CORE_UVTCP_UV_ERROR;
    }
    int rc = start_reading(tcp);
    if (rc < 0) {
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        uv_timer_stop(&tcp->timer);
        return CORE_UVTCP_UV_ERROR;
    }
    if (tcp->ssl) tls_drive(tcp);
    return CORE_UVTCP_OK;
}

core_uvtcp_status_t core_uvtcp_write(core_uvtcp_t *tcp,
                                     const void *data, size_t length,
                                     unsigned timeout_ms,
                                     core_uvtcp_callback callback,
                                     void *userdata)
{
    if (!tcp || tcp->closing || !tcp->connected) return CORE_UVTCP_CLOSED;
    if (tcp->op != OP_NONE) return CORE_UVTCP_BUSY;
    if (!callback || (!data && length)) return CORE_UVTCP_INVALID_ARGUMENT;
    if (length == 0) {
        callback(tcp, CORE_UVTCP_OK, 0, NULL, 0, userdata);
        return CORE_UVTCP_OK;
    }

    if (tcp->ssl) {
        tcp->tls_write_buf = malloc(length);
        if (!tcp->tls_write_buf) return CORE_UVTCP_NOMEM;
        memcpy(tcp->tls_write_buf, data, length);
        tcp->tls_write_len = length;
        tcp->tls_write_off = 0;
        tcp->tls_write_done = 0;
        if (tcp_arm(tcp, OP_WRITE, timeout_ms, callback, userdata) < 0) {
            tcp->op = OP_NONE;
            tcp->callback = NULL;
            tcp->userdata = NULL;
            free(tcp->tls_write_buf);
            tcp->tls_write_buf = NULL;
            tcp->tls_write_len = tcp->tls_write_off = 0;
            return CORE_UVTCP_UV_ERROR;
        }
        tls_drive(tcp);
        return CORE_UVTCP_OK;
    }

    if (length > UINT_MAX) return CORE_UVTCP_TOO_BIG;
    core_uvtcp_write_req_t *write_req = malloc(sizeof(*write_req) + length);
    if (!write_req) return CORE_UVTCP_NOMEM;
    write_req->tcp = tcp;
    write_req->len = length;
    memcpy(write_req->data, data, length);
    uv_buf_t buf = uv_buf_init(write_req->data, (unsigned int)length);
    if (tcp_arm(tcp, OP_WRITE, timeout_ms, callback, userdata) < 0) {
        free(write_req);
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        return CORE_UVTCP_UV_ERROR;
    }
    tcp->refs++;
    int rc = uv_write(&write_req->req, (uv_stream_t *)&tcp->stream,
                      &buf, 1, on_plain_write);
    if (rc < 0) {
        tcp->refs--;
        free(write_req);
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        uv_timer_stop(&tcp->timer);
        return CORE_UVTCP_UV_ERROR;
    }
    return CORE_UVTCP_OK;
}

core_uvtcp_status_t core_uvtcp_start_tls(core_uvtcp_t *tcp,
                                         const char *hostname,
                                         int verify,
                                         unsigned timeout_ms,
                                         core_uvtcp_callback callback,
                                         void *userdata)
{
    if (!tcp || tcp->closing || !tcp->connected) return CORE_UVTCP_CLOSED;
    if (tcp->op != OP_NONE || tcp->ssl) return CORE_UVTCP_BUSY;
    if (!hostname || !*hostname || !callback) return CORE_UVTCP_INVALID_ARGUMENT;

    SSL_CTX *ctx = get_client_context();
    if (!ctx) return CORE_UVTCP_TLS_ERROR;
    SSL *ssl = SSL_new(ctx);
    BIO *read_bio = BIO_new(BIO_s_mem());
    BIO *write_bio = BIO_new(BIO_s_mem());
    if (!ssl || !read_bio || !write_bio) {
        if (ssl) SSL_free(ssl);
        BIO_free(read_bio);
        BIO_free(write_bio);
        return CORE_UVTCP_NOMEM;
    }
    BIO_set_mem_eof_return(read_bio, -1);
    SSL_set_bio(ssl, read_bio, write_bio);
    SSL_set_connect_state(ssl);
    SSL_set_verify(ssl, verify ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);
    if (SSL_set_tlsext_host_name(ssl, hostname) != 1 ||
        (verify && SSL_set1_host(ssl, hostname) != 1)) {
        SSL_free(ssl);
        return CORE_UVTCP_TLS_ERROR;
    }

    tcp->ssl = ssl;
    tcp->tls_rbio = read_bio;
    tcp->tls_wbio = write_bio;
    tcp->tls_handshake_done = 0;
    if (tcp_arm(tcp, OP_TLS, timeout_ms, callback, userdata) < 0) {
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        tcp->ssl = NULL;
        tcp->tls_rbio = tcp->tls_wbio = NULL;
        SSL_free(ssl);
        return CORE_UVTCP_UV_ERROR;
    }
    int rc = start_reading(tcp);
    if (rc < 0) {
        tcp->op = OP_NONE;
        tcp->callback = NULL;
        tcp->userdata = NULL;
        tcp->ssl = NULL;
        tcp->tls_rbio = tcp->tls_wbio = NULL;
        SSL_free(ssl);
        uv_timer_stop(&tcp->timer);
        return CORE_UVTCP_UV_ERROR;
    }
    tls_drive(tcp);
    return CORE_UVTCP_OK;
}
