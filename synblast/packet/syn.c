#include "syn.h"
#include "cookie.h"
#include "pkt.h"
#include <string.h>

int syn_init(struct eth_hdr_t *out,
              const syn_scan_options_t *cfg,
              scan_target_t *target,
              uint16_t pkt_id)
{
    if (out == NULL || cfg == NULL || target == NULL)
        return 1;

    eth_init(out, pkt_id);
    scan_target_swap(target);
    memcpy(out->dst_mac, cfg->gateway_mac, 6);
    memcpy(out->src_mac, cfg->if_mac, 6);

    memcpy(out->ip.src_ip, cfg->if_ipv4, 4);
    memcpy(out->ip.dst_ip, target->ip, 4);

    out->ip.tcp.src_port = cfg->src_port;
    out->ip.tcp.dst_port = target->port;

    sign_packet(out, cfg->key, cfg->key_len);
    return 0;
}
