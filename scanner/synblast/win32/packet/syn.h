#ifndef SYN_H
#define SYN_H

#include "pkt.h"
#include "config.h"
#include <stdint.h>

int syn_init(struct eth_hdr_t *out,
              const syn_scan_options_t *cfg,
              scan_target_t *target,
              uint16_t pkt_id);

#endif
