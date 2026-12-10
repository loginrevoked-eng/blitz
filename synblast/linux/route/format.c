#include "format.h"
#include <stdio.h>

static void format_ipv4(uint32_t ip_net_order, char out[16])
{
    const uint8_t *b = (const uint8_t *)&ip_net_order;
    snprintf(out, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

int route_sprintf(const struct route_t *r, char *out, size_t len)
{
    if (!out || len == 0) {
        return -1;
    }

    if (!r || r->if_name[0] == '\0') {
        return snprintf(out, len, "Route: (invalid or empty)");
    }

    char if_ip_str[16] = {0};
    format_ipv4(r->if_addr.ipv4, if_ip_str);

    char gw_ip_str[16] = {0};
    format_ipv4(r->gw_addr.ipv4, gw_ip_str);

    return snprintf(
        out, len,
        "Interface: %s\n"
        "Self MAC:  %02X:%02X:%02X:%02X:%02X:%02X | IPv4: %s\n"
        "GW   MAC:  %02X:%02X:%02X:%02X:%02X:%02X | IPv4: %s",
        r->if_name,
        r->if_addr.mac[0], r->if_addr.mac[1], r->if_addr.mac[2],
        r->if_addr.mac[3], r->if_addr.mac[4], r->if_addr.mac[5],
        if_ip_str,
        r->gw_addr.mac[0], r->gw_addr.mac[1], r->gw_addr.mac[2],
        r->gw_addr.mac[3], r->gw_addr.mac[4], r->gw_addr.mac[5],
        gw_ip_str
    );
}
