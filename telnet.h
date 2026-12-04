#ifndef TELNET_H
#define TELNET_H

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <uv.h>

#define TELNET_READ_BUF_SIZE 1024

typedef enum {
    TELNET_SE   = 240,
    TELNET_SB   = 250,
    TELNET_WILL = 251,
    TELNET_WONT = 252,
    TELNET_DO   = 253,
    TELNET_DONT = 254,
    TELNET_IAC  = 255
} telnet_cmd_t;

typedef enum {
    STATE_WAIT_USER,
    STATE_WAIT_PASS,
    STATE_SEND_CMD,
    STATE_SEND_QUIT,
    STATE_DONE,
    STATE_COUNT
} telnet_phase_t;

typedef void (*telnet_login_cb)(const char *addr, int port, const char *username, const char *password);
typedef void (*telnet_auth_cb)(const char *addr, int port,
                               const char *username, const char *password,
                               void *userdata);
typedef void (*telnet_task_freed_cb)(void *user_data, size_t freed_bytes);

typedef struct {
    const char *user_regex;
    const char *pass_regex;
    const char *cmd_regex;
    const char *quit_regex;
    const char *fail_regex;
} telnet_rconfig_t;

typedef struct {
    uv_tcp_t socket;
    uv_connect_t connect_req;
    uv_timer_t timeout_timer;
    char read_buf[TELNET_READ_BUF_SIZE];
    int active_handles;
    bool heap_allocated;
    size_t accounted_bytes;
    telnet_task_freed_cb on_freed;
    void *freed_userdata;

    telnet_phase_t phase;
    pcre2_code *phase_re[STATE_COUNT];
    pcre2_code *fail_re;

    char addr[64];
    int port;
    uint64_t timeout_ms;
    const char *username;
    const char *password;
    const char *command;
    telnet_login_cb on_login;
    telnet_auth_cb on_auth_failure;
    void *on_auth_failure_userdata;
    telnet_auth_cb on_auth_success;
    void *on_auth_success_userdata;
} telnet_state_t;

void telnet_init_rconfig(telnet_rconfig_t *cfg,
                         const char *user_re,
                         const char *pass_re,
                         const char *cmd_re,
                         const char *quit_re,
                         const char *fail_re);

void telnet_free_rconfig(telnet_state_t *ts);

void telnet_init(uv_loop_t *loop, telnet_state_t *ts, const telnet_rconfig_t *rconfig,
                 const char *addr, int port, uint64_t timeout_ms,
                 const char *user, const char *pass, const char *cmd,
                 telnet_login_cb on_login);

void telnet_connect(telnet_state_t *ts);

void telnet_try_login(uv_loop_t *loop, telnet_state_t *ts, const telnet_rconfig_t *rconfig,
                      const char *addr, int port, uint64_t timeout_ms,
                      const char *user, const char *pass, const char *cmd,
                      telnet_login_cb on_login,
                      telnet_auth_cb on_auth_failure,
                      void *on_auth_failure_userdata,
                      telnet_auth_cb on_auth_success,
                      void *on_auth_success_userdata);

telnet_state_t *telnet_task_new(void);
size_t telnet_track_task(telnet_state_t *state,
                         telnet_task_freed_cb on_freed,
                         void *user_data);

#endif // TELNET_H
