#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../route/route.h"

typedef struct
{
    uint8_t if_mac[6];
    uint8_t if_ipv4[4];
    uint8_t gateway_mac[6];
    uint16_t src_port;
    const uint8_t *key;
    size_t key_len;
} syn_scan_options_t;


static inline void syn_options_init(syn_scan_options_t *cfg, const struct route_t *route, uint16_t port, const uint8_t *key, size_t key_len)
{
    if (!cfg || !route) {
        return;
    }

    memset(cfg, 0, sizeof(*cfg));
    memcpy(cfg->if_mac, route->if_addr.mac, 6);
    memcpy(cfg->if_ipv4, &route->if_addr.ipv4, 4);
    memcpy(cfg->gateway_mac, route->gw_addr.mac, 6);
    cfg->src_port = port;
    cfg->key = key;
    cfg->key_len = key_len;
}

#endif
