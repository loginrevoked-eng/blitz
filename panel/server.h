#ifndef SERVER_H
#define SERVER_H

#include <stddef.h>
#include <pthread.h>

#define MAX_UNJOINED 64

typedef struct {
    char host[64];
    int port;
} Address;

void address_to_string(const Address *addr, char *out, size_t out_size);

typedef enum {
    TCP_OK = 0,
    TCP_ERR_SOCKET,
    TCP_ERR_BIND,
    TCP_ERR_LISTEN,
    TCP_ERR_ACCEPT,
    TCP_ERR_CONNECTION_CLOSED,
} TcpStatus;

const char *tcp_status_str(TcpStatus status);

typedef struct TcpServer TcpServer;

typedef struct {
    void (*on_sock_create)(TcpServer *server);
    void (*on_bind)(TcpServer *server, const Address *addr);
    void (*on_connect)(TcpServer *server, int conn_fd, const Address *addr, void *user_data);
    void (*on_disconnect)(TcpServer *server, const Address *addr);
    void (*on_close)(TcpServer *server);
} ServerCallbacks;

struct TcpServer {
    Address address;
    ServerCallbacks callbacks;
    int sock_fd;
    void *user_data;

    pthread_mutex_t unjoined_lock;
    pthread_t unjoined[MAX_UNJOINED];
    volatile int *unjoined_done[MAX_UNJOINED]; /* each points to a heap int the worker thread sets to 1 when done */
    int unjoined_count;
};

void tcp_server_init(TcpServer *server, Address address, ServerCallbacks callbacks, void *user_data);
TcpStatus tcp_server_create_sock(TcpServer *server);
TcpStatus tcp_server_bind(TcpServer *server);
TcpStatus tcp_server_accept(TcpServer *server);
void tcp_server_close(TcpServer *server);
TcpStatus tcp_server_start(TcpServer *server);

/* --- generic line-framed raw I/O, knows nothing about JSON ---------------- */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} ReadBuf;

void readbuf_init(ReadBuf *buf);
void readbuf_free(ReadBuf *buf);

/* Sends `text` followed by '\n'. */
TcpStatus tcp_send_line(int conn_fd, const char *text);

/*
 * Reads one '\n'-terminated line from conn_fd, pulling more bytes into buf as needed.
 * On success, *out_line is a newly allocated NUL-terminated string the caller must free().
 */
TcpStatus tcp_read_line(ReadBuf *buf, int conn_fd, char **out_line);

#endif