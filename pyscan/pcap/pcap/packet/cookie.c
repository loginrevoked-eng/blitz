#include "cookie.h"
#include "endian.h"
#include "nanosha256.h"

#include <string.h>

typedef struct
{
    uint8_t src_ip[4];
    uint16_t src_port;
    uint8_t dst_ip[4];
    uint16_t dst_port;
} scan_cookie_t;

static uint32_t compute_cookie(scan_cookie_t cookie, const uint8_t *key, size_t key_len)
{
    uint8_t digest[32];
    uint8_t tuple[12];

    memcpy(tuple, cookie.src_ip, 4);
    write_u16_be(tuple + 4, cookie.src_port);
    memcpy(tuple + 6, cookie.dst_ip, 4);
    write_u16_be(tuple + 10, cookie.dst_port);

    nanosha256_ctx ctx;
    nanosha256_init(&ctx);
    if (key != NULL && key_len > 0)
        nanosha256_update(&ctx, key, key_len);
    nanosha256_update(&ctx, tuple, sizeof(tuple));
    nanosha256_final(&ctx, digest);

    return read_u32_be(digest);
}

void sign_packet(struct eth_hdr_t *eth, const uint8_t *key, size_t key_len)
{
    if (eth == NULL)
        return;

    scan_cookie_t cookie;
    memcpy(cookie.src_ip, eth->ip.src_ip, 4);
    cookie.src_port = eth->ip.tcp.src_port;
    memcpy(cookie.dst_ip, eth->ip.dst_ip, 4);
    cookie.dst_port = eth->ip.tcp.dst_port;

    eth->ip.tcp.seq = compute_cookie(cookie, key, key_len);
}

int check_cookie(const struct eth_hdr_t *reply, const uint8_t *key, size_t key_len)
{
    if (reply == NULL)
        return 1;

    scan_cookie_t cookie;
    memcpy(cookie.src_ip, reply->ip.dst_ip, 4);
    cookie.src_port = reply->ip.tcp.dst_port;
    memcpy(cookie.dst_ip, reply->ip.src_ip, 4);
    cookie.dst_port = reply->ip.tcp.src_port;

    uint32_t expected = compute_cookie(cookie, key, key_len);
    return (reply->ip.tcp.ack - 1u == expected) ? 0 : 1;
}
