#include "packet.h"
#include <string.h>

static inline void put_be16(uint8_t dst[2], uint16_t v)
{
    dst[0] = (uint8_t)(v >> 8);
    dst[1] = (uint8_t)(v & 0xFF);
}

static inline uint16_t get_be16(const uint8_t src[2])
{
    return (uint16_t)(((uint16_t)src[0] << 8) | src[1]);
}

int arp_build_request(struct arp_packet_t *pkt, uint8_t src_mac[6], uint8_t src_ip[4], uint8_t target_ip[4])
{
    if (pkt == NULL || src_mac == NULL || src_ip == NULL || target_ip == NULL)
        return 1;

    memset(pkt->eth.dst_mac, 0xFF, 6);
    memcpy(pkt->eth.src_mac, src_mac, 6);
    put_be16(pkt->eth.ethertype, ETH_P_ARP);

    put_be16(pkt->arp.htype, ARP_HRD_ETHER);
    put_be16(pkt->arp.ptype, ETH_P_IP);
    pkt->arp.hlen = 6;
    pkt->arp.plen = 4;
    put_be16(pkt->arp.oper, ARP_OP_REQUEST);

    memcpy(pkt->arp.sha, src_mac, 6);
    memcpy(pkt->arp.spa, src_ip, 4);
    memset(pkt->arp.tha, 0x00, 6);
    memcpy(pkt->arp.tpa, target_ip, 4);

    return 0;
}

int arp_from_wire(struct arp_packet_t *pkt, const uint8_t *buf, size_t len, uint16_t oper)
{
    if (pkt == NULL || buf == NULL || len < sizeof(*pkt))
        return 1;

    const struct arp_packet_t *wire = (const struct arp_packet_t *)buf;

    if (get_be16(wire->eth.ethertype) != ETH_P_ARP)
        return 1;

    if (get_be16(wire->arp.htype) != ARP_HRD_ETHER ||
        get_be16(wire->arp.ptype) != ETH_P_IP ||
        wire->arp.hlen != 6 ||
        wire->arp.plen != 4 ||
        get_be16(wire->arp.oper) != oper)
        return 1;

    memcpy(pkt, wire, sizeof(*pkt));
    return 0;
}
