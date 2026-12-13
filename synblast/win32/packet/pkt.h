#ifndef PKT_H
#define PKT_H

#include <stddef.h>
#include <stdint.h>

enum
{
    ETH_HLEN = 14,
    IP_HLEN = 20,
    TCP_HLEN = 20,
    SYN_ETH_PKT_LEN = 54,
};

enum
{
    PKT_TCP_FIN = 0x01,
    PKT_TCP_SYN = 0x02,
    PKT_TCP_RST = 0x04,
    PKT_TCP_PSH = 0x08,
    PKT_TCP_ACK = 0x10,
    PKT_TCP_URG = 0x20,
    PKT_TCP_ECE = 0x40,
    PKT_TCP_CWR = 0x80,
    TCP_FLAG_SYN_ACK = PKT_TCP_SYN | PKT_TCP_ACK,
    TCP_FLAG_RST_ACK = PKT_TCP_RST | PKT_TCP_ACK,
    TCP_FLAG_FIN_ACK = PKT_TCP_FIN | PKT_TCP_ACK,
};

typedef struct {
    uint8_t ip[4];
    uint16_t port;
} scan_target_t;

struct tcp_hdr_t
{
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq;
    uint32_t ack;
    uint16_t flags;
    uint16_t window;
    const uint8_t *payload;
    size_t payload_len;
};

struct ip_hdr_t
{
    uint8_t src_ip[4];
    uint8_t dst_ip[4];
    uint8_t ttl;
    uint16_t pkt_id;
    struct tcp_hdr_t tcp;
};

struct eth_hdr_t
{
    uint8_t dst_mac[6];
    uint8_t src_mac[6];
    uint16_t ethertype;
    struct ip_hdr_t ip;
};

void eth_init(struct eth_hdr_t *eth, uint16_t pkt_id);
size_t eth_to_bytes(const struct eth_hdr_t *eth, uint8_t *out, size_t cap);
int eth_from_wire(struct eth_hdr_t *out, size_t len, const uint8_t *data);
uint64_t scan_target_key(const scan_target_t *t);
void scan_target_swap(scan_target_t *target);
#endif
