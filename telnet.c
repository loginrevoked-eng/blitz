#include "telnet.h"
#include "synblast/logging/logging.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uv_write_t req;
    char data[];
} telnet_write_req_t;

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>

static pcre2_code *compile_regex(const char *pattern) {
    if (!pattern) return NULL;

    int err_num;
    PCRE2_SIZE err_offset;

    /* PCRE2_CASELESS: case-insensitive matching
     * PCRE2_DOLLAR_ENDONLY: '$' matches ONLY the absolute end of the buffer (ignores trailing \n) */
    uint32_t options = PCRE2_CASELESS | PCRE2_DOLLAR_ENDONLY;

    pcre2_code *re = pcre2_compile(
        (PCRE2_SPTR)pattern,
        PCRE2_ZERO_TERMINATED,
        options,
        &err_num,
        &err_offset,
        NULL
    );

    if (!re) {
        PCRE2_UCHAR err_buf[256];
        pcre2_get_error_message(err_num, err_buf, sizeof(err_buf));
        error("Regex compile failed (%s) at offset %zu: %s", err_buf, err_offset, pattern);
        exit(1);
    }

    /* Optional JIT optimization (falls back gracefully to standard interpreter if unsupported) */
    pcre2_jit_compile(re, PCRE2_JIT_COMPLETE);

    return re;
}


static bool match_regex(pcre2_code *re, const char *subject) {
    if (!re) return false;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, NULL);
    int rc = pcre2_match(re, (PCRE2_SPTR)subject, PCRE2_ZERO_TERMINATED, 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

void telnet_init_rconfig(telnet_rconfig_t *cfg,
                         const char *user_re,
                         const char *pass_re,
                         const char *cmd_re,
                         const char *quit_re,
                         const char *fail_re) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->user_regex = user_re;
    cfg->pass_regex = pass_re;
    cfg->cmd_regex  = cmd_re;
    cfg->quit_regex = quit_re;
    cfg->fail_regex = fail_re;
}

void telnet_free_rconfig(telnet_state_t *ts) {
    for (int i = 0; i < STATE_COUNT; i++) {
        if (ts->phase_re[i]) {
            pcre2_code_free(ts->phase_re[i]);
            ts->phase_re[i] = NULL;
        }
    }
    if (ts->fail_re) {
        pcre2_code_free(ts->fail_re);
        ts->fail_re = NULL;
    }
}

static void on_handle_close(uv_handle_t *handle) {
    telnet_state_t *ts = (telnet_state_t *)handle->data;
    ts->active_handles--;
    if (ts->active_handles == 0) {
        telnet_free_rconfig(ts);
        if (ts->on_freed) {
            telnet_task_freed_cb on_freed = ts->on_freed;
            void *freed_userdata = ts->freed_userdata;
            size_t accounted_bytes = ts->accounted_bytes;
            ts->on_freed = NULL;
            on_freed(freed_userdata, accounted_bytes);
        }
        if (ts->heap_allocated) {
            free(ts);
        }
    }
}

static void close_session(telnet_state_t *ts) {
    if (!uv_is_closing((uv_handle_t *)&ts->timeout_timer)) {
        uv_timer_stop(&ts->timeout_timer);
        uv_close((uv_handle_t *)&ts->timeout_timer, on_handle_close);
    }
    if (!uv_is_closing((uv_handle_t *)&ts->socket)) {
        uv_close((uv_handle_t *)&ts->socket, on_handle_close);
    }
}

static void on_timeout(uv_timer_t *timer) {
    telnet_state_t *ts = (telnet_state_t *)timer->data;
    warn("Connection to %s:%d timed out", ts->addr, ts->port);
    close_session(ts);
}

static void alloc_buf(uv_handle_t *handle, size_t size, uv_buf_t *buf) {
    (void)size;
    telnet_state_t *ts = (telnet_state_t *)handle->data;
    buf->base = ts->read_buf;
    buf->len = sizeof(ts->read_buf);
}

static void on_write(uv_write_t *req, int status) {
    if (status < 0 && status != UV_ECANCELED) {
        error("Write error: %s", uv_strerror(status));
    }
    free(req);
}

static void send_bytes(telnet_state_t *ts, const void *data, size_t len) {
    telnet_write_req_t *wreq = malloc(sizeof(telnet_write_req_t) + len);
    if (!wreq) {
        error("Out of memory allocating write buffer");
        return;
    }
    memcpy(wreq->data, data, len);

    uv_buf_t buf = uv_buf_init(wreq->data, (unsigned int)len);
    uv_write(&wreq->req, (uv_stream_t *)&ts->socket, &buf, 1, on_write);
}

static void send_line(telnet_state_t *ts, const char *text) {
    size_t len = strlen(text);
    telnet_write_req_t *wreq = malloc(sizeof(telnet_write_req_t) + len + 2);
    if (!wreq) {
        error("Out of memory allocating line buffer");
        return;
    }
    memcpy(wreq->data, text, len);
    wreq->data[len] = '\r';
    wreq->data[len + 1] = '\n';

    debug(">> %s", text);
    uv_buf_t buf = uv_buf_init(wreq->data, (unsigned int)(len + 2));
    uv_write(&wreq->req, (uv_stream_t *)&ts->socket, &buf, 1, on_write);
}

static void on_read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf) {
    telnet_state_t *ts = (telnet_state_t *)stream->data;

    if (nread <= 0) {
        if (nread < 0 && nread != UV_EOF) {
            error("Read error: %s", uv_strerror((int)nread));
        }
        close_session(ts);
        return;
    }

    uv_timer_again(&ts->timeout_timer);

    unsigned char *raw = (unsigned char *)buf->base;
    char text[TELNET_READ_BUF_SIZE];
    int text_len = 0;

    for (ssize_t i = 0; i < nread; i++) {
        if (raw[i] == TELNET_IAC && i + 2 < nread) {
            telnet_cmd_t cmd = raw[i + 1];
            unsigned char opt = raw[i + 2];
            telnet_cmd_t reply_cmd = (cmd == TELNET_DO || cmd == TELNET_DONT) ? TELNET_WONT : TELNET_DONT;

            unsigned char reply[3] = {TELNET_IAC, reply_cmd, opt};
            send_bytes(ts, reply, sizeof(reply));
            i += 2;
        } else if (text_len < (int)sizeof(text) - 1) {
            text[text_len++] = (char)raw[i];
        }
    }
    text[text_len] = '\0';

    if (text_len == 0) return;

    debug("<< %s", text);

    if (match_regex(ts->fail_re, text)) {
        if (ts->on_auth_failure) {
            ts->on_auth_failure(ts->addr, ts->port, ts->username, ts->password,
                                ts->on_auth_failure_userdata);
        } else {
            info_m(1, "%sAuthentication failed on %s:%d%s",
                   ANSI_RED, ts->addr, ts->port, ANSI_RESET);
        }
        close_session(ts);
        return;
    }

    if (!match_regex(ts->phase_re[ts->phase], text)) return;

    switch (ts->phase) {
        case STATE_WAIT_USER:
            send_line(ts, ts->username);
            ts->phase = STATE_WAIT_PASS;
            break;

        case STATE_WAIT_PASS:
            send_line(ts, ts->password);
            ts->phase = STATE_SEND_CMD;
            break;

        case STATE_SEND_CMD:
            if (ts->on_auth_success)
                ts->on_auth_success(ts->addr, ts->port, ts->username, ts->password,
                                    ts->on_auth_success_userdata);
            if (ts->on_login) {
                ts->on_login(ts->addr, ts->port, ts->username, ts->password);
            }
            send_line(ts, ts->command);
            ts->phase = STATE_SEND_QUIT;
            break;

        case STATE_SEND_QUIT:
            send_line(ts, "quit");
            ts->phase = STATE_DONE;
            break;

        case STATE_DONE:
        case STATE_COUNT:
            break;
    }
}

static void on_connect(uv_connect_t *req, int status) {
    telnet_state_t *ts = (telnet_state_t *)req->data;
    if (status < 0) {
        error("Connect to %s:%d failed: %s", ts->addr, ts->port, uv_strerror(status));
        close_session(ts);
        return;
    }

    info("Connected to %s:%d", ts->addr, ts->port);
    uv_read_start((uv_stream_t *)&ts->socket, alloc_buf, on_read);
}

void telnet_init(uv_loop_t *loop, telnet_state_t *ts, const telnet_rconfig_t *rconfig,
                 const char *addr, int port, uint64_t timeout_ms,
                 const char *user, const char *pass, const char *cmd,
                 telnet_login_cb on_login) {
    bool was_heap = ts->heap_allocated;
    memset(ts, 0, sizeof(*ts));
    ts->heap_allocated = was_heap;

    /* Compile all patterns with: REG_EXTENDED | REG_ICASE (Do NOT use REG_NEWLINE)
     * Run on the last ~256 bytes of your buffer AFTER stripping ANSI escape codes & IAC bytes. */
    static const telnet_rconfig_t default_rconfig = {
        /* Matches: "login:", "login as:", "Username:", "User ID:", "Account:", "Enter username:"
         * Anchored to start-of-line + end-of-stream so "Last login: ..." MOTDs never false-trigger. */
        .user_regex = "(^|[\r\n])[[:space:]]*(enter[[:space:]]+)?(user([[:space:]]*(name|id))?|login([[:space:]]+as)?|account)[[:space:]]*:[[:space:]]*$",

        /* Matches: "Password:", "assword:" (handles dropped first byte), "Passcode:", "PIN:", "Secret:" */
        .pass_regex = "(^|[\r\n])[[:space:]]*(enter[[:space:]]+)?(p?ass(word|code|phrase)?|pin|secret)[[:space:]]*:[[:space:]]*$",

        /* Matches:
         * - Cisco / Arista:   "Router>", "Router*#", "Switch(config-if)# "
         * - Linux / BSD:      "user@host:~$ ", "[root@host /tmp]# ", "admin@pfsense% "
         * - Juniper Junos:    "admin@junos> ", "admin@junos# "
         * - Huawei VRP:       "<Huawei>", "[Huawei-GigabitEthernet0/0/1]"
         * - MikroTik:         "[admin@MikroTik] > " */
        .cmd_regex  = "(^|[\r\n])[[:space:]]*(\\[?[a-zA-Z0-9._*-]+(@[a-zA-Z0-9._-]+)?([:/~a-zA-Z0-9._()-]+)?\\]?[[:space:]]*[>#\\$%]|<[a-zA-Z0-9._-]+>|\\[[a-zA-Z0-9._~/-]+\\])[[:space:]]*$",

        /* Matches explicit disconnect banners OR dropping back to a parent terminal server shell */
        .quit_regex = "(^|[\r\n])[[:space:]]*((connection closed|bye|goodbye|logout|logged out|session terminated)[[:space:]]*|(\\[?[a-zA-Z0-9._*-]+(@[a-zA-Z0-9._-]+)?\\]?[[:space:]]*[>#\\$%][[:space:]]*))$",

        /* Matches Cisco, Linux PAM, RADIUS/TACACS+, and embedded RTOS auth errors */
        .fail_regex = "(^|[\r\n])[[:space:]]*(%?[[:space:]]*(access|permission|auth(entication|orization)?)[[:space:]]+(denied|failed|rejected)|login[[:space:]]+(incorrect|failed|invalid)|bad[[:space:]]+passwords?|invalid[[:space:]]+(user(name)?|pass(word)?|login|credentials))"
    };


    const telnet_rconfig_t *cfg = rconfig ? rconfig : &default_rconfig;

    ts->phase = STATE_WAIT_USER;
    snprintf(ts->addr, sizeof(ts->addr), "%s", addr ? addr : "");
    ts->port = port;
    ts->timeout_ms = timeout_ms;
    ts->username = user;
    ts->password = pass;
    ts->command = cmd;
    ts->on_login = on_login;
    ts->active_handles = 2;

    ts->phase_re[STATE_WAIT_USER] = compile_regex(cfg->user_regex);
    ts->phase_re[STATE_WAIT_PASS] = compile_regex(cfg->pass_regex);
    ts->phase_re[STATE_SEND_CMD]  = compile_regex(cfg->cmd_regex);
    ts->phase_re[STATE_SEND_QUIT] = compile_regex(cfg->quit_regex);
    ts->phase_re[STATE_DONE]      = NULL;
    ts->fail_re                   = compile_regex(cfg->fail_regex);

    uv_tcp_init(loop, &ts->socket);
    uv_timer_init(loop, &ts->timeout_timer);

    ts->socket.data = ts;
    ts->connect_req.data = ts;
    ts->timeout_timer.data = ts;

    uv_timer_start(&ts->timeout_timer, on_timeout, ts->timeout_ms, ts->timeout_ms);
}

void telnet_connect(telnet_state_t *ts) {
    struct sockaddr_in dest;
    uv_ip4_addr(ts->addr, ts->port, &dest);
    uv_tcp_connect(&ts->connect_req, &ts->socket, (const struct sockaddr *)&dest, on_connect);
}

void telnet_try_login(uv_loop_t *loop, telnet_state_t *ts, const telnet_rconfig_t *rconfig,
                      const char *addr, int port, uint64_t timeout_ms,
                      const char *user, const char *pass, const char *cmd,
                      telnet_login_cb on_login,
                      telnet_auth_cb on_auth_failure,
                      void *on_auth_failure_userdata,
                      telnet_auth_cb on_auth_success,
                      void *on_auth_success_userdata)
{
    //info_m(1, "starting telnet login attempt on %s:%d with the following pair %s:%s", addr, port, user, pass);
    telnet_init(loop, ts, rconfig, addr, port, timeout_ms, user, pass, cmd, on_login);
    ts->on_auth_failure = on_auth_failure;
    ts->on_auth_failure_userdata = on_auth_failure_userdata;
    ts->on_auth_success = on_auth_success;
    ts->on_auth_success_userdata = on_auth_success_userdata;
    telnet_connect(ts);
}

telnet_state_t *telnet_task_new(void) {
    telnet_state_t *ts = calloc(1, sizeof(telnet_state_t));
    if (ts) {
        ts->heap_allocated = true;
    }
    return ts;
}

size_t telnet_track_task(telnet_state_t *ts,
                         telnet_task_freed_cb on_freed,
                         void *user_data) {
    if (!ts) return 0;

    size_t bytes = sizeof(*ts);
    for (int i = 0; i < STATE_COUNT; ++i) {
        if (ts->phase_re[i]) {
            PCRE2_SIZE regex_bytes = 0;
            if (pcre2_pattern_info(ts->phase_re[i], PCRE2_INFO_SIZE,
                                   &regex_bytes) == 0)
                bytes += (size_t)regex_bytes;
        }
    }

    if (ts->fail_re) {
        PCRE2_SIZE regex_bytes = 0;
        if (pcre2_pattern_info(ts->fail_re, PCRE2_INFO_SIZE,
                               &regex_bytes) == 0)
            bytes += (size_t)regex_bytes;
    }

    ts->accounted_bytes = bytes;
    ts->on_freed = on_freed;
    ts->freed_userdata = user_data;
    return bytes;
}
