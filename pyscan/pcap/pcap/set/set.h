#ifndef HASHSET_H
#define HASHSET_H

#include <stddef.h>
#include <stdint.h>
#include "../packet/pkt.h"

typedef struct scan_target_hashset_entry_t scan_target_hashset_entry_t;

typedef struct {
    scan_target_hashset_entry_t **buckets;
    size_t capacity;
} scan_target_hashset_t;

int scan_target_hashset_init(scan_target_hashset_t *set, size_t capacity);
int scan_target_hashset_put(scan_target_hashset_t *set, const scan_target_t *target);
int scan_target_hashset_get(scan_target_hashset_t *set, scan_target_t *target);
int scan_target_hashset_exists(const scan_target_hashset_t *set, const scan_target_t *target);
int scan_target_hashset_discard(scan_target_hashset_t *set, const scan_target_t *target);
void scan_target_hashset_clear(scan_target_hashset_t *set);

#endif // HASHSET_H
