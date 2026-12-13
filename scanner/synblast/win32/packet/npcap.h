#ifndef NPCAP_H
#define NPCAP_H

#include <pcap/pcap.h>
#include <stddef.h>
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

typedef struct
{
    pcap_send_queue *queue;
    size_t capacity;
    size_t count;
} pcap_batch_t;

pcap_t *open_pcap(const struct route_t *r, uint16_t src_port);
pcap_send_error pcap_send(pcap_t *hndl, const struct eth_hdr_t *pkt);
pcap_recv_error pcap_recv(const syn_scan_options_t *cfg, pcap_t *hndl, uint32_t *addr, uint16_t *port);

int pcap_batch_init(pcap_batch_t *batch, size_t capacity);
pcap_send_error pcap_batch_push_or_flush(pcap_t *hndl, pcap_batch_t *batch, const struct eth_hdr_t *pkt);
pcap_send_error pcap_batch_flush(pcap_t *hndl, pcap_batch_t *batch);
void pcap_batch_free(pcap_batch_t *batch);

#endif
