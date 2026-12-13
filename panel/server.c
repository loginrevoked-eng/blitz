#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>

void address_to_string(const Address *addr, char *out, size_t out_size) {
    snprintf(out, out_size, "%s:%d", addr->host, addr->port);
}

const char *tcp_status_str(TcpStatus status) {
    switch (status) {
        case TCP_OK: return "ok";
        case TCP_ERR_SOCKET: return "socket creation failed";
        case TCP_ERR_BIND: return "bind failed";
        case TCP_ERR_LISTEN: return "listen failed";
        case TCP_ERR_ACCEPT: return "accept failed";
        case TCP_ERR_CONNECTION_CLOSED: return "peer closed the connection";
        default: return "unknown error";
    }
}

void tcp_server_init(TcpServer *server, Address address, ServerCallbacks callbacks, void *user_data) {
    server->address = address;
    server->callbacks = callbacks;
    server->sock_fd = -1;
    server->user_data = user_data;
    server->unjoined_count = 0;
    pthread_mutex_init(&server->unjoined_lock, NULL);
}

TcpStatus tcp_server_create_sock(TcpServer *server) {
    server->sock_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server->sock_fd < 0) {
        return TCP_ERR_SOCKET;
    }

    int opt = 1;
    setsockopt(server->sock_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (server->callbacks.on_sock_create) {
        server->callbacks.on_sock_create(server);
    }
    return TCP_OK;
}

TcpStatus tcp_server_bind(TcpServer *server) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)server->address.port);

    if (inet_pton(AF_INET, server->address.host, &addr.sin_addr) <= 0) {
        return TCP_ERR_BIND;
    }
    if (bind(server->sock_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        return TCP_ERR_BIND;
    }
    if (listen(server->sock_fd, SOMAXCONN) < 0) {
        return TCP_ERR_LISTEN;
    }

    if (server->callbacks.on_bind) {
        server->callbacks.on_bind(server, &server->address);
    }
    return TCP_OK;
}

typedef struct {
    TcpServer *server;
    int conn_fd;
    Address address;
    volatile int *done_flag;
} ConnArgs;

static void *connection_trampoline(void *arg) {
    ConnArgs *args = (ConnArgs *)arg;
    TcpServer *server = args->server;

    if (server->callbacks.on_connect) {
        server->callbacks.on_connect(server, args->conn_fd, &args->address, server->user_data);
    }

    close(args->conn_fd);

    if (server->callbacks.on_disconnect) {
        server->callbacks.on_disconnect(server, &args->address);
    }

    *args->done_flag = 1;
    free(args);
    return NULL;
}

static void reap_finished(TcpServer *server) {
    pthread_mutex_lock(&server->unjoined_lock);

    int kept = 0;
    for (int i = 0; i < server->unjoined_count; i++) {
        if (*server->unjoined_done[i]) {
            pthread_join(server->unjoined[i], NULL);
            free((void *)server->unjoined_done[i]);
            continue;
        }
        server->unjoined[kept] = server->unjoined[i];
        server->unjoined_done[kept] = server->unjoined_done[i];
        kept++;
    }
    server->unjoined_count = kept;

    pthread_mutex_unlock(&server->unjoined_lock);
}

static void join_oldest(TcpServer *server) {
    pthread_mutex_lock(&server->unjoined_lock);

    if (server->unjoined_count > 0) {
        pthread_t oldest = server->unjoined[0];
        volatile int *oldest_flag = server->unjoined_done[0];

        memmove(&server->unjoined[0], &server->unjoined[1],
                (size_t)(server->unjoined_count - 1) * sizeof(pthread_t));
        memmove(&server->unjoined_done[0], &server->unjoined_done[1],
                (size_t)(server->unjoined_count - 1) * sizeof(volatile int *));
        server->unjoined_count--;

        pthread_mutex_unlock(&server->unjoined_lock);
        pthread_join(oldest, NULL);
        free((void *)oldest_flag);
        return;
    }

    pthread_mutex_unlock(&server->unjoined_lock);
}

static void track_unjoined(TcpServer *server, pthread_t thread, volatile int *done_flag) {
    pthread_mutex_lock(&server->unjoined_lock);
    server->unjoined[server->unjoined_count] = thread;
    server->unjoined_done[server->unjoined_count] = done_flag;
    server->unjoined_count++;
    pthread_mutex_unlock(&server->unjoined_lock);
}

TcpStatus tcp_server_accept(TcpServer *server) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);

    int conn_fd = accept(server->sock_fd, (struct sockaddr *)&client_addr, &addr_len);
    if (conn_fd < 0) {
        return TCP_ERR_ACCEPT;
    }

    ConnArgs *args = malloc(sizeof(ConnArgs));
    args->server = server;
    args->conn_fd = conn_fd;
    inet_ntop(AF_INET, &client_addr.sin_addr, args->address.host, sizeof(args->address.host));
    args->address.port = ntohs(client_addr.sin_port);

    volatile int *done_flag = malloc(sizeof(int));
    *done_flag = 0;
    args->done_flag = done_flag;

    reap_finished(server);

    if (server->unjoined_count >= MAX_UNJOINED) {
        join_oldest(server);
    }

    pthread_t thread;
    if (pthread_create(&thread, NULL, connection_trampoline, args) != 0) {
        close(conn_fd);
        free(args);
        free((void *)done_flag);
        return TCP_ERR_ACCEPT;
    }

    track_unjoined(server, thread, done_flag);
    return TCP_OK;
}

void tcp_server_close(TcpServer *server) {
    if (server->sock_fd >= 0) {
        close(server->sock_fd);
        server->sock_fd = -1;

        pthread_mutex_lock(&server->unjoined_lock);
        for (int i = 0; i < server->unjoined_count; i++) {
            pthread_join(server->unjoined[i], NULL);
            free((void *)server->unjoined_done[i]);
        }
        server->unjoined_count = 0;
        pthread_mutex_unlock(&server->unjoined_lock);

        if (server->callbacks.on_close) {
            server->callbacks.on_close(server);
        }
    }
}

TcpStatus tcp_server_start(TcpServer *server) {
    TcpStatus status = tcp_server_create_sock(server);
    if (status != TCP_OK) {
        return status;
    }

    status = tcp_server_bind(server);
    if (status != TCP_OK) {
        tcp_server_close(server);
        return status;
    }

    while (1) {
        status = tcp_server_accept(server);
        if (status != TCP_OK) {
            break;
        }
    }

    tcp_server_close(server);
    return status;
}

void readbuf_init(ReadBuf *buf) {
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void readbuf_free(ReadBuf *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

static void readbuf_append(ReadBuf *buf, const char *data, size_t n) {
    if (buf->len + n > buf->cap) {
        buf->cap = (buf->len + n) * 2 + 64;
        buf->data = realloc(buf->data, buf->cap);
    }
    memcpy(buf->data + buf->len, data, n);
    buf->len += n;
}

static long find_newline(const ReadBuf *buf) {
    for (size_t i = 0; i < buf->len; i++) {
        if (buf->data[i] == '\n') {
            return (long)i;
        }
    }
    return -1;
}

static void readbuf_consume(ReadBuf *buf, size_t n) {
    memmove(buf->data, buf->data + n, buf->len - n);
    buf->len -= n;
}

TcpStatus tcp_send_line(int conn_fd, const char *text) {
    size_t len = strlen(text);

    char *line = malloc(len + 2);
    memcpy(line, text, len);
    line[len] = '\n';
    line[len + 1] = '\0';

    ssize_t sent = send(conn_fd, line, len + 1, 0);
    free(line);

    return sent < 0 ? TCP_ERR_CONNECTION_CLOSED : TCP_OK;
}

TcpStatus tcp_read_line(ReadBuf *buf, int conn_fd, char **out_line) {
    char chunk[4096];
    long nl;

    while ((nl = find_newline(buf)) < 0) {
        ssize_t n = recv(conn_fd, chunk, sizeof(chunk), 0);
        if (n <= 0) {
            return TCP_ERR_CONNECTION_CLOSED;
        }
        readbuf_append(buf, chunk, (size_t)n);
    }

    char *line = malloc((size_t)nl + 1);
    memcpy(line, buf->data, (size_t)nl);
    line[nl] = '\0';
    readbuf_consume(buf, (size_t)nl + 1);

    *out_line = line;
    return TCP_OK;
}