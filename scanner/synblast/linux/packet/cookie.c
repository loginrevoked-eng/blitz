#include "cookie.h"
#include "endian.h"
#include "fnv.h"

#include <stdint.h>
#include <string.h>

typedef struct
{
    uint8_t src_ip[4];
    uint16_t src_port;
    uint8_t dst_ip[4];
    uint16_t dst_port;
} scan_cookie_t;


static uint32_t scan_cookie_to_bytes(const scan_cookie_t *cookie, uint8_t *out, uint32_t cap)
{
    if (!cookie || !out || cap < 12) {
        return 0;
    }

    memcpy(out, cookie->src_ip, 4);
    write_u16_be(out + 4, cookie->src_port);
    memcpy(out + 6, cookie->dst_ip, 4);
    write_u16_be(out + 10, cookie->dst_port);

    return 12;
}

static uint32_t compute_cookie(scan_cookie_t cookie)
{
    uint8_t tuple[sizeof(scan_cookie_t)];
    return fnv1a_32(tuple, scan_cookie_to_bytes(&cookie, tuple, sizeof(tuple)));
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

    eth->ip.tcp.seq = compute_cookie(cookie);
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

    uint32_t expected = compute_cookie(cookie);
    return (reply->ip.tcp.ack - 1u == expected) ? 0 : 1;
}
