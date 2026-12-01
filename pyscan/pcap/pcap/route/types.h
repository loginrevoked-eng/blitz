#ifndef ROUTE_TYPES_H
#define ROUTE_TYPES_H

#include <stdint.h>

struct mac_ip_t {
    uint8_t  mac[6];
    uint32_t ipv4;
    uint32_t netmask;
};

struct route_t {
    char            if_name[128];
    struct mac_ip_t if_addr;
    struct mac_ip_t gw_addr;
};

#endif // ROUTE_TYPES_H
