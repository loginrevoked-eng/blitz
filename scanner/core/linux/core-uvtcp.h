#ifndef CORE_UVTCP_H
#define CORE_UVTCP_H

#include <stddef.h>
#include <stdint.h>
#include <uv.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct core_uvtcp core_uvtcp_t;

typedef enum {
    CORE_UVTCP_OK = 0,
    CORE_UVTCP_EOF,
    CORE_UVTCP_TIMEOUT,
    CORE_UVTCP_UV_ERROR,
    CORE_UVTCP_INVALID_ADDRESS,
    CORE_UVTCP_NOMEM,
    CORE_UVTCP_BUSY,
    CORE_UVTCP_CLOSED,
    CORE_UVTCP_TLS_ERROR,
    CORE_UVTCP_TOO_BIG,
    CORE_UVTCP_INVALID_ARGUMENT
} core_uvtcp_status_t;

typedef enum {
    CORE_UVTCP_READ_ANY = 0, /* complete after at least one byte */
    CORE_UVTCP_READ_EXACT,   /* complete after exactly `length` bytes */
    CORE_UVTCP_READ_ALL      /* complete when the peer closes */
} core_uvtcp_read_mode_t;

/* `data` is non-NULL only for read completions and is borrowed for the
 * duration of the callback. On a read timeout or EOF it contains any partial
 * data received before that condition. uv_status is a libuv error code when
 * status is CORE_UVTCP_UV_ERROR, otherwise zero. */
typedef void (*core_uvtcp_callback)(core_uvtcp_t *tcp,
                                    core_uvtcp_status_t status,
                                    int uv_status,
                                    const void *data, size_t length,
                                    void *userdata);

/* All functions must be called on the thread running `loop`. Accepted
 * operations call their callback once, on that loop thread; a callback may
 * run before the initiating function returns if the operation completes
 * immediately. A non-OK return means the operation was not accepted and its
 * callback will not be called. A timeout of zero disables the timeout. A
 * connection permits one pending operation at a time. */
core_uvtcp_status_t core_uvtcp_connect(uv_loop_t *loop,
                                       const char *ip, uint16_t port,
                                       unsigned timeout_ms,
                                       core_uvtcp_callback callback,
                                       void *userdata,
                                       core_uvtcp_t **out_tcp);

core_uvtcp_status_t core_uvtcp_read(core_uvtcp_t *tcp,
                                    core_uvtcp_read_mode_t mode,
                                    size_t length, unsigned timeout_ms,
                                    core_uvtcp_callback callback,
                                    void *userdata);

core_uvtcp_status_t core_uvtcp_write(core_uvtcp_t *tcp,
                                     const void *data, size_t length,
                                     unsigned timeout_ms,
                                     core_uvtcp_callback callback,
                                     void *userdata);

/* Performs a TLS client handshake. `hostname` is used for SNI; certificate
 * chain and hostname verification are performed only when `verify` is nonzero. */
core_uvtcp_status_t core_uvtcp_start_tls(core_uvtcp_t *tcp,
                                         const char *hostname,
                                         int verify,
                                         unsigned timeout_ms,
                                         core_uvtcp_callback callback,
                                         void *userdata);

/* Call once. The handle must not be used afterward. Any pending operation
 * completes with CORE_UVTCP_CLOSED. */
void core_uvtcp_close(core_uvtcp_t *tcp);

const char *core_uvtcp_status_string(core_uvtcp_status_t status);

#ifdef __cplusplus
}
#endif

#endif
