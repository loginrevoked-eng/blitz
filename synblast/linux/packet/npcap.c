#include "npcap.h"
#include "cookie.h"
#include "endian.h"
#include "../scanlogger/scanlogger.h"

#include <errno.h>
#include <stdlib.h>
#include <limits.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

static pcap_t *open_handle(const struct route_t *r)
{
    if (!r || *r->if_name == '\0') {
        scan_logger_error("Cannot open handle on invalid route");
        return NULL;
    }

    scan_logger_debug("Opening live handle on %s", r->if_name);

    char errbuf[PCAP_ERRBUF_SIZE] = {0};
    pcap_t *handle = pcap_open_live(r->if_name, 65535, 1, 1000, errbuf);
    if (!handle) {
        scan_logger_error("pcap_open_live failed for %s: %s", r->if_name, errbuf);
        return NULL;
    }

    return handle;
}

static int set_filters(pcap_t *hndl, uint16_t src_port)
{
    if (!hndl) {
        scan_logger_error("Cannot set filter on NULL handle");
        return 1;
    }

    char expr[32];
    snprintf(expr, sizeof(expr), "tcp dst port %u", src_port);

    struct bpf_program filter = {0};
    if (pcap_compile(hndl, &filter, expr, 1, PCAP_NETMASK_UNKNOWN) == -1) {
        scan_logger_error("pcap_compile failed for '%s': %s", expr, pcap_geterr(hndl));
        return 1;
    }

    if (pcap_setfilter(hndl, &filter) == -1) {
        scan_logger_error("pcap_setfilter failed for '%s': %s", expr, pcap_geterr(hndl));
        pcap_freecode(&filter);
        return 1;
    }

    scan_logger_debug("BPF filter applied: %s", expr);
    pcap_freecode(&filter);
    return 0;
}

pcap_t *open_pcap(const struct route_t *r, uint16_t src_port)
{
    pcap_t *hndl = open_handle(r);
    if (!hndl) {
        return NULL;
    }

    if (set_filters(hndl, src_port) != 0) {
        pcap_close(hndl);
        return NULL;
    }

    return hndl;
}

pcap_send_error pcap_send(pcap_t *hndl, const struct eth_hdr_t *pkt)
{
    if (!hndl || !pkt) {
        return PCAP_SEND_INVALID_ARG;
    }

    uint8_t bytes[SYN_ETH_PKT_LEN];
    size_t len = eth_to_bytes(pkt, bytes, sizeof(bytes));
    if (len == 0) {
        scan_logger_error("Failed to serialize packet");
        return PCAP_SEND_SERIALIZE_ERR;
    }

    if (pcap_sendpacket(hndl, bytes, (int)len) != 0) {
        scan_logger_error("pcap failed to send: %s", pcap_geterr(hndl));
        return PCAP_SEND_ERR;
    }

    return PCAP_SEND_OK;
}

int pcap_batch_init(pcap_batch_t *batch, size_t capacity)
{
    if (!batch) return -1;
    if (!capacity) capacity = 1;
    if (capacity > SIZE_MAX / SYN_ETH_PKT_LEN) return -1;
    batch->packets = malloc(capacity * SYN_ETH_PKT_LEN);
    if (!batch->packets) return -1;
    batch->capacity = capacity;
    batch->count = 0;
    return 0;
}

pcap_send_error pcap_batch_flush(pcap_t *hndl, pcap_batch_t *batch)
{
    if (!hndl || !batch || (!batch->packets && batch->capacity)) return PCAP_SEND_INVALID_ARG;
    pcap_send_error status = PCAP_SEND_OK;
    for (size_t i = 0; i < batch->count; ++i) {
        if (pcap_sendpacket(hndl, batch->packets + i * SYN_ETH_PKT_LEN, SYN_ETH_PKT_LEN) != 0) {
            scan_logger_error("pcap send failed: %s", pcap_geterr(hndl));
            status = PCAP_SEND_ERR;
            break;
        }
    }
    batch->count = 0;
    return status;
}

pcap_send_error pcap_batch_push_or_flush(pcap_t *hndl, pcap_batch_t *batch, const struct eth_hdr_t *pkt)
{
    if (!hndl || !batch || !batch->packets || !pkt) return PCAP_SEND_INVALID_ARG;
    if (batch->count == batch->capacity) {
        pcap_send_error e = pcap_batch_flush(hndl, batch);
        if (e != PCAP_SEND_OK) return e;
    }
    uint8_t *dst = batch->packets + batch->count * SYN_ETH_PKT_LEN;
    size_t len = eth_to_bytes(pkt, dst, SYN_ETH_PKT_LEN);
    if (len != SYN_ETH_PKT_LEN) return PCAP_SEND_SERIALIZE_ERR;
    ++batch->count;
    if (batch->count == batch->capacity) return pcap_batch_flush(hndl, batch);
    return PCAP_SEND_OK;
}

void pcap_batch_free(pcap_batch_t *batch)
{
    if (!batch) return;
    free(batch->packets);
    batch->packets = NULL;
    batch->capacity = batch->count = 0;
}

pcap_recv_error pcap_recv(const syn_scan_options_t *cfg, pcap_t *hndl, uint32_t *addr, uint16_t *port)
{
    if (!cfg || !hndl) {
        return PCAP_RECV_ERR;
    }

    struct pcap_pkthdr *header;
    const u_char *pkt_data;
    int res = pcap_next_ex(hndl, &header, &pkt_data);

    if (res == 0) {
        return PCAP_RECV_TIMEOUT;
    }

    if (res < 0) {
        scan_logger_error("pcap_next_ex error: %s", pcap_geterr(hndl));
        return PCAP_RECV_ERR;
    }

    struct eth_hdr_t eth;
    if (eth_from_wire(&eth, (size_t)header->caplen, (const uint8_t *)pkt_data) != 0) {
        return PCAP_RECV_IGNORE;
    }

    if (memcmp(eth.ip.dst_ip, cfg->if_ipv4, 4) != 0 ||
        eth.ip.tcp.dst_port != cfg->src_port) {
        return PCAP_RECV_IGNORE;
    }

    if (check_cookie(&eth, cfg->key, cfg->key_len) != 0) {
        scan_logger_debug("Dropped packet: invalid SYN cookie");
        return PCAP_RECV_IGNORE;
    }

    uint16_t f = eth.ip.tcp.flags;
    if ((f & TCP_FLAG_SYN_ACK) == TCP_FLAG_SYN_ACK || (f & TCP_FLAG_RST)) {
        if (addr) {
            *addr = read_u32_be(eth.ip.src_ip);
        }
        if (port) {
            *port = eth.ip.tcp.src_port;
        }
        return (f & TCP_FLAG_RST) ? PCAP_RECV_CLOSED : PCAP_RECV_OPEN;
    }

    return PCAP_RECV_IGNORE;
}
