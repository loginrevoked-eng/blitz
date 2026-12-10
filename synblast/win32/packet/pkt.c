#include "pkt.h"
#include "endian.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum
{
    IP_VERSION_4_IHL_5 = 0x45,
    IP_PROTOCOL_TCP = 6,
    TCP_DATA_OFFSET_5_WORDS = (5 << 12),
};

enum
{
    TCP_OFFSET_SRC_PORT = 0,
    TCP_OFFSET_DST_PORT = 2,
    TCP_OFFSET_SEQ = 4,
    TCP_OFFSET_ACK = 8,
    TCP_OFFSET_DATA_OFFSET_AND_FLAGS = 12,
    TCP_OFFSET_WINDOW = 14,
    TCP_OFFSET_CHECKSUM = 16,
    TCP_OFFSET_URGENT_POINTER = 18,
};

enum
{
    IP_OFFSET_VERSION_AND_IHL = 0,
    IP_OFFSET_TOS = 1,
    IP_OFFSET_TOTAL_LENGTH = 2,
    IP_OFFSET_PACKET_ID = 4,
    IP_OFFSET_FLAGS_AND_FRAGMENT = 6,
    IP_OFFSET_TTL = 8,
    IP_OFFSET_PROTOCOL = 9,
    IP_OFFSET_CHECKSUM = 10,
    IP_OFFSET_SRC_IP = 12,
    IP_OFFSET_DST_IP = 16,
};

enum
{
    ETH_OFFSET_DST_MAC = 0,
    ETH_OFFSET_SRC_MAC = 6,
    ETH_OFFSET_ETHERTYPE = 12,
};

#ifdef EDGY_SIGNATURE
static inline void eth_set_pkt_id(struct eth_hdr_t *eth, uint16_t pkt_id)
{
    (void)pkt_id;
    eth->ip.pkt_id = ((uint16_t)':' << 8) | '<';//this is little endian but i dont know how wireshark will read it so IDGAF
}
#else
static inline void eth_set_pkt_id(struct eth_hdr_t *eth, uint16_t pkt_id)
{
    eth->ip.pkt_id = pkt_id;
}
#endif


static uint32_t csum_add(uint32_t sum, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i + 1 < len; i += 2)
        sum += read_u16_be(data + i);
    if (len & 1)
        sum += (uint32_t)data[len - 1] << 8;
    return sum;
}

static uint16_t csum_fold(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFF);
}

uint16_t calculate_checksum(const uint8_t *data, size_t len)
{
    return csum_fold(csum_add(0, data, len));
}

void tcp_init(struct tcp_hdr_t *t)
{
    memset(t, 0, sizeof(*t));
    t->flags = TCP_FLAG_SYN;
    t->window = 65535;
}

void ip_init(struct ip_hdr_t *ip)
{
    memset(ip, 0, sizeof(*ip));
    ip->ttl = 64;
    ip->pkt_id = 54321;
    tcp_init(&ip->tcp);
}

void eth_init(struct eth_hdr_t *eth, uint16_t pkt_id)
{
    memset(eth, 0, sizeof(*eth));
    eth->ethertype = 0x0800;
    ip_init(&eth->ip);
    eth_set_pkt_id(eth, pkt_id);
}

static void tcp_write_header(const struct tcp_hdr_t *t, uint8_t *out)
{
    write_u16_be(out + TCP_OFFSET_SRC_PORT, t->src_port);
    write_u16_be(out + TCP_OFFSET_DST_PORT, t->dst_port);
    write_u32_be(out + TCP_OFFSET_SEQ, t->seq);
    write_u32_be(out + TCP_OFFSET_ACK, t->ack);
    write_u16_be(out + TCP_OFFSET_DATA_OFFSET_AND_FLAGS, TCP_DATA_OFFSET_5_WORDS | t->flags);
    write_u16_be(out + TCP_OFFSET_WINDOW, t->window);
    write_u16_be(out + TCP_OFFSET_CHECKSUM, 0);
    write_u16_be(out + TCP_OFFSET_URGENT_POINTER, 0);
}

static void tcp_write_payload(const struct tcp_hdr_t *t, uint8_t *out)
{
    if (t->payload_len > 0 && t->payload != NULL)
        memcpy(out + TCP_HLEN, t->payload, t->payload_len);
}

static uint16_t tcp_compute_checksum(const uint8_t src_ip[4], const uint8_t dst_ip[4],
                                     const uint8_t *segment, size_t segment_len)
{
    uint8_t pseudo_header[12];
    memcpy(pseudo_header, src_ip, 4);
    memcpy(pseudo_header + 4, dst_ip, 4);
    pseudo_header[8] = 0;
    pseudo_header[9] = IP_PROTOCOL_TCP;
    write_u16_be(pseudo_header + 10, (uint16_t)segment_len);

    uint32_t sum = csum_add(0, pseudo_header, sizeof(pseudo_header));
    sum = csum_add(sum, segment, segment_len);
    return csum_fold(sum);
}

size_t tcp_to_bytes(const struct tcp_hdr_t *t, const uint8_t src_ip[4], const uint8_t dst_ip[4],
                    uint8_t *out, size_t cap)
{
    if (t == NULL || src_ip == NULL || dst_ip == NULL || out == NULL)
        return 0;

    size_t segment_len = TCP_HLEN + t->payload_len;
    if (cap < segment_len)
        return 0;

    tcp_write_header(t, out);
    tcp_write_payload(t, out);

    uint16_t checksum = tcp_compute_checksum(src_ip, dst_ip, out, segment_len);
    write_u16_be(out + TCP_OFFSET_CHECKSUM, checksum);
    return segment_len;
}

static void ip_write_header(const struct ip_hdr_t *ip, size_t total_length, uint8_t *out)
{
    out[IP_OFFSET_VERSION_AND_IHL] = IP_VERSION_4_IHL_5;
    out[IP_OFFSET_TOS] = 0;
    write_u16_be(out + IP_OFFSET_TOTAL_LENGTH, (uint16_t)total_length);
    write_u16_be(out + IP_OFFSET_PACKET_ID, ip->pkt_id);
    write_u16_be(out + IP_OFFSET_FLAGS_AND_FRAGMENT, 0);
    out[IP_OFFSET_TTL] = ip->ttl;
    out[IP_OFFSET_PROTOCOL] = IP_PROTOCOL_TCP;
    write_u16_be(out + IP_OFFSET_CHECKSUM, 0);
    memcpy(out + IP_OFFSET_SRC_IP, ip->src_ip, 4);
    memcpy(out + IP_OFFSET_DST_IP, ip->dst_ip, 4);
}

size_t ip_to_bytes(const struct ip_hdr_t *ip, uint8_t *out, size_t cap)
{
    if (ip == NULL || out == NULL)
        return 0;

    size_t total_length = IP_HLEN + TCP_HLEN + ip->tcp.payload_len;
    if (total_length > 0xFFFF || cap < total_length)
        return 0;

    ip_write_header(ip, total_length, out);
    write_u16_be(out + IP_OFFSET_CHECKSUM, calculate_checksum(out, IP_HLEN));

    size_t tcp_len = tcp_to_bytes(&ip->tcp, ip->src_ip, ip->dst_ip, out + IP_HLEN, cap - IP_HLEN);
    if (tcp_len == 0)
        return 0;

    return total_length;
}

static void eth_write_header(const struct eth_hdr_t *eth, uint8_t *out)
{
    memcpy(out + ETH_OFFSET_DST_MAC, eth->dst_mac, 6);
    memcpy(out + ETH_OFFSET_SRC_MAC, eth->src_mac, 6);
    write_u16_be(out + ETH_OFFSET_ETHERTYPE, eth->ethertype);
}

size_t eth_to_bytes(const struct eth_hdr_t *eth, uint8_t *out, size_t cap)
{
    if (eth == NULL || out == NULL || cap < ETH_HLEN)
        return 0;

    eth_write_header(eth, out);

    size_t ip_len = ip_to_bytes(&eth->ip, out + ETH_HLEN, cap - ETH_HLEN);
    if (ip_len == 0)
        return 0;

    return ETH_HLEN + ip_len;
}

int eth_from_wire(struct eth_hdr_t *out, size_t len, const uint8_t *data)
{
    if (out == NULL || data == NULL || len < SYN_ETH_PKT_LEN)
        return 1;
    if (read_u16_be(data + ETH_OFFSET_ETHERTYPE) != 0x0800)
        return 1;

    uint8_t ver_ihl = data[ETH_HLEN + IP_OFFSET_VERSION_AND_IHL];
    if ((ver_ihl >> 4) != 4)
        return 1;

    size_t ihl = (size_t)(ver_ihl & 0x0F) * 4;
    if (ihl < IP_HLEN || len < ETH_HLEN + ihl + TCP_HLEN)
        return 1;
    if (data[ETH_HLEN + IP_OFFSET_PROTOCOL] != IP_PROTOCOL_TCP)
        return 1;

    size_t t = ETH_HLEN + ihl;
    uint16_t offset_flags = read_u16_be(data + t + TCP_OFFSET_DATA_OFFSET_AND_FLAGS);
    size_t tcp_hlen = (size_t)(offset_flags >> 12) * 4;
    if (tcp_hlen < TCP_HLEN || len < t + tcp_hlen)
        return 1;

    size_t ip_total_len = (size_t)read_u16_be(data + ETH_HLEN + IP_OFFSET_TOTAL_LENGTH);
    if (ip_total_len < ihl + tcp_hlen)
        return 1;

    size_t end = ETH_HLEN + ip_total_len;
    if (end > len)
        end = len;
    size_t pstart = t + tcp_hlen;

    memset(out, 0, sizeof(*out));
    memcpy(out->dst_mac, data + ETH_OFFSET_DST_MAC, 6);
    memcpy(out->src_mac, data + ETH_OFFSET_SRC_MAC, 6);
    out->ethertype = 0x0800;

    struct ip_hdr_t *ip = &out->ip;
    ip->pkt_id = read_u16_be(data + ETH_HLEN + IP_OFFSET_PACKET_ID);
    ip->ttl = data[ETH_HLEN + IP_OFFSET_TTL];
    memcpy(ip->src_ip, data + ETH_HLEN + IP_OFFSET_SRC_IP, 4);
    memcpy(ip->dst_ip, data + ETH_HLEN + IP_OFFSET_DST_IP, 4);

    struct tcp_hdr_t *tcp = &ip->tcp;
    tcp->src_port = read_u16_be(data + t + TCP_OFFSET_SRC_PORT);
    tcp->dst_port = read_u16_be(data + t + TCP_OFFSET_DST_PORT);
    tcp->seq = read_u32_be(data + t + TCP_OFFSET_SEQ);
    tcp->ack = read_u32_be(data + t + TCP_OFFSET_ACK);
    tcp->flags = offset_flags & 0x01FF;
    tcp->window = read_u16_be(data + t + TCP_OFFSET_WINDOW);
    if (pstart < end) {
        tcp->payload = data + pstart;
        tcp->payload_len = end - pstart;
    }
    return 0;
}

uint64_t scan_target_key(const scan_target_t *t)
{
    if (t == NULL)
        return 0;
    return ((uint64_t)read_u32_be(t->ip) << 16) | (uint64_t)t->port;
}


void scan_target_swap(scan_target_t *target)
{
    uint32_t v;
    memcpy(&v, target->ip, 4);
    v = (v >> 24)
      | ((v >> 8) & 0x0000FF00u)
      | ((v << 8) & 0x00FF0000u)
      | (v << 24);
    memcpy(target->ip, &v, 4);
}
