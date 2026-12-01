#ifndef ARP_PKT_H
#define ARP_PKT_H

#include <stddef.h>
#include <stdint.h>

#define ETH_P_ARP       0x0806
#define ETH_P_IP        0x0800
#define ARP_HRD_ETHER   1
#define ARP_OP_REQUEST  1
#define ARP_OP_REPLY    2

struct eth_hdr_t
{
    uint8_t dst_mac[6];
    uint8_t src_mac[6];
    uint8_t ethertype[2];
};

struct arp_hdr_t
{
    uint8_t htype[2];
    uint8_t ptype[2];
    uint8_t hlen;
    uint8_t plen;
    uint8_t oper[2];
    uint8_t sha[6];
    uint8_t spa[4];
    uint8_t tha[6];
    uint8_t tpa[4];
};

struct arp_packet_t
{
    struct eth_hdr_t eth;
    struct arp_hdr_t arp;
};

int arp_build_request(struct arp_packet_t *pkt, uint8_t src_mac[6], uint8_t src_ip[4], uint8_t target_ip[4]);
int arp_from_wire(struct arp_packet_t *pkt, const uint8_t *buf, size_t len, uint16_t oper);

#endif
