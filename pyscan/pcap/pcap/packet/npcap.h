#ifndef NPCAP_H
#define NPCAP_H

#include <pcap/pcap.h>
#include <stdint.h>

#include "pkt.h"
#include "config.h"
#include "../route/route.h"

typedef enum
{
    PCAP_SEND_OK = 0,
    PCAP_SEND_INVALID_ARG,
    PCAP_SEND_SERIALIZE_ERR,
    PCAP_SEND_ERR,
} pcap_send_error;

typedef enum
{
    PCAP_RECV_ERR = -1,
    PCAP_RECV_IGNORE = 0,
    PCAP_RECV_CLOSED,
    PCAP_RECV_OPEN,
    PCAP_RECV_TIMEOUT,
} pcap_recv_error;

pcap_t *open_pcap(const struct route_t *r, uint16_t src_port);
pcap_send_error pcap_send(pcap_t *hndl, const struct eth_hdr_t *pkt);
pcap_recv_error pcap_recv(const syn_scan_options_t *cfg, pcap_t *hndl, uint32_t *addr, uint16_t *port);

#endif
