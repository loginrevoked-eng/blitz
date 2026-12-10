#ifndef ARP_SWEEP_H
#define ARP_SWEEP_H

#include "map.h"
#include "../picker/addr/cidr.h"

int arp_sweep(const cidr_range_t *target, const cidr_range_t *this_device,
              struct arp_cache_t *ac, uint32_t rx_timeout_ms);

#endif
