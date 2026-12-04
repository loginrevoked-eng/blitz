#ifndef POOL_EXCLUSION_H
#define POOL_EXCLUSION_H

#include <stdint.h>
#include <stddef.h>

#include "cidr.h"

typedef struct {
    uint32_t net;
    uint32_t mask;
} cidr_mask;

typedef int (*exclude_range_callback)(uint64_t start, uint64_t end, void *context);

/* always excludes cloudflare ranges; optionally excludes private/reserved ranges. */
int exclude(ipv4_t ip, int exclude_private_reserved);

/* visits the portions of [start, end] that are not excluded. */
int exclude_ranges(uint64_t start, uint64_t end, int exclude_private_reserved,
    exclude_range_callback callback, void *context);

#endif
