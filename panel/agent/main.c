#define _GNU_SOURCE

#include "pingpong.h"
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    const char *host;
    const char *port;
    const char *path;
} http_target_t;

static atomic_bool g_interrupted = false;

static void on_sigint(int sig) {
    (void)sig;
    atomic_store(&g_interrupted, true);
}

static void sleep_ms(uint64_t ms) {
    struct timespec ts = {
        .tv_sec  = (time_t)(ms / 1000),
        .tv_nsec = (long)((ms % 1000) * 1000000L)
    };
    thrd_sleep(&ts, NULL);
}

static void ensure_default_settings(SqliteDB *db) {
    DbField cols[2] = {
        { .name = "component", .value = "TEXT" },
        { .name = "libdir",    .value = "TEXT" }
    };
    db_create_table(db, "settings", cols, 2, "component");

    DbField row[2] = {
        { .name = "component", .value = "task_executor" },
        { .name = "libdir",    .value = "./tasks_cache" }
    };
    db_upsert_row(db, "settings", row, 2, "component");
}

static gcont_t get_hostname(void) {
    return gcont_from_pchar("node-01");
}

static void process_pong(const char *http_resp, size_t len) {
    if (!http_resp || len == 0) {
        return;
    }

    /* Separate HTTP headers from JSON body (\r\n\r\n) */
    const char *body = strstr(http_resp, "\r\n\r\n");
    if (!body) {
        fprintf(stderr, "[PONG] Invalid HTTP response\n");
        return;
    }
    body += 4;

    /* Check HTTP status line (e.g., "HTTP/1.1 200 OK") */
    int status_code = 0;
    if (sscanf(http_resp, "HTTP/%*d.%*d %d", &status_code) != 1 || status_code < 200 || status_code >= 300) {
        fprintf(stderr, "[PONG] Server returned HTTP %d: %s\n", status_code, body);
        return;
    }

    printf("[PONG] Received (%d): %s\n", status_code, body);

    /* TODO: Parse `body` with jsmn into a PONG ping_pong_t or trigger immediate task sync */
}

static void submit_ping(const ping_pong_t *msg, const http_target_t *target) {
    if (!msg || !target) {
        return;
    }

    /* 1. Stage JSON body into anonymous RAM fd to get exact Content-Length */
    int mem_fd = memfd_create("ping_body", 0);
    if (mem_fd < 0) {
        perror("[PING] memfd_create");
        return;
    }

    int body_len = ping_pong_write_json_fileno(mem_fd, msg);
    if (body_len < 0) {
        fprintf(stderr, "[PING] Failed to serialize JSON\n");
        close(mem_fd);
        return;
    }

    /* 2. Connect to target HTTP server */
    struct addrinfo hints = {
        .ai_family   = AF_UNSPEC,
        .ai_socktype = SOCK_STREAM
    };
    struct addrinfo *res = NULL;

    if (getaddrinfo(target->host, target->port, &hints, &res) != 0) {
        fprintf(stderr, "[PING] Failed to resolve %s:%s\n", target->host, target->port);
        close(mem_fd);
        return;
    }

    int sock_fd = -1;
    for (struct addrinfo *rp = res; rp != NULL; rp = rp->ai_next) {
        sock_fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (sock_fd >= 0 && connect(sock_fd, rp->ai_addr, rp->ai_addrlen) == 0) {
            break;
        }
        if (sock_fd >= 0) {
            close(sock_fd);
        }
        sock_fd = -1;
    }
    freeaddrinfo(res);

    if (sock_fd < 0) {
        fprintf(stderr, "[PING] Connect failed (%s:%s): %s\n",
                target->host, target->port, strerror(errno));
        close(mem_fd);
        return;
    }

    /* 3. Cork socket, send HTTP headers + zero-copy sendfile body, then uncork */
    int cork = 1;
    setsockopt(sock_fd, IPPROTO_TCP, TCP_CORK, &cork, sizeof(cork));

    dprintf(sock_fd,
            "POST %s HTTP/1.1\r\n"
            "Host: %s:%s\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: %d\r\n"
            "Connection: close\r\n\r\n",
            target->path, target->host, target->port, body_len);

    off_t offset = 0;
    size_t remaining = (size_t)body_len;
    while (remaining > 0) {
        ssize_t sent = sendfile(sock_fd, mem_fd, &offset, remaining);
        if (sent <= 0) {
            if (sent < 0 && errno == EINTR) continue;
            fprintf(stderr, "[PING] sendfile failed: %s\n", strerror(errno));
            break;
        }
        remaining -= (size_t)sent;
    }

    cork = 0;
    setsockopt(sock_fd, IPPROTO_TCP, TCP_CORK, &cork, sizeof(cork));
    close(mem_fd);

    /* 4. Read HTTP response and hand off to process_pong */
    char resp_buf[4096];
    size_t total_read = 0;
    while (total_read < sizeof(resp_buf) - 1) {
        ssize_t n = read(sock_fd, resp_buf + total_read, sizeof(resp_buf) - 1 - total_read);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        total_read += (size_t)n;
    }
    resp_buf[total_read] = '\0';
    close(sock_fd);

    if (total_read > 0) {
        process_pong(resp_buf, total_read);
    }
}

static void on_ping_pong_tick(const ping_pong_t *msg, uint64_t tick_interval_ms, void *ud) {
    (void)tick_interval_ms;
    const http_target_t *target = (const http_target_t *)ud;
    submit_ping(msg, target);
}

int main(void) {
    signal(SIGINT, on_sigint);

    http_target_t ping_target = {
        .host = "127.0.0.1",
        .port = "8080",
        .path = "/ping"
    };

    ping_pong_worker_t worker;
    if (agent_is_first_run(ping_target.host, ping_target.port, "/whoami")) {
        uint8_t retries = 10;
        uint16_t backoff = 850;
        if (!try_agent_enroll(ping_target.host, ping_target.port, "/register", retries, backoff)) {
            fprintf(stderr, "Agent enrollment failed after %u retries.\n", retries);
            return 1;
        }
    }

    if (!ping_pong_worker_init(&worker, &g_interrupted)) {
        fprintf(stderr, "Failed to init ping-pong worker\n");
        return 1;
    }

    if (!ping_pong_init_executor(&worker, "http://127.0.0.1:8080/registry", "./agent.db", 30000)) {
        fprintf(stderr, "Failed to init task executor\n");
        ping_pong_worker_destroy(&worker);
        return 1;
    }

    ensure_default_settings(&worker.executor.db);

    ping_pong_worker_set_tick_cb(&worker, on_ping_pong_tick, &ping_target);
    ping_pong_worker_add_status(&worker, "hostname", get_hostname, GCONT_PCHAR);

    if (!ping_pong_start_worker(&worker, 5000)) {
        fprintf(stderr, "Failed to start ping-pong worker\n");
        ping_pong_worker_destroy(&worker);
        return 1;
    }

    printf("Agent running. Press Ctrl+C to stop.\n");
    while (!atomic_load(&g_interrupted)) {
        sleep_ms(200);
    }

    printf("\nShutting down...\n");
    ping_pong_stop_worker(&worker);
    ping_pong_worker_destroy(&worker);

    return 0;
}
