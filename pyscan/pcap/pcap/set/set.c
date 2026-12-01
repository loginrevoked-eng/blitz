#include "hashset.h"
#include <stdlib.h>
#include <string.h>

#define FNV1A_64_OFFSET UINT64_C(14695981039346656037)
#define FNV1A_64_PRIME  UINT64_C(1099511628211)

struct scan_target_hashset_entry_t {
    scan_target_t target;
    struct scan_target_hashset_entry_t *next;
};

static uint64_t fnv1a_64(const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint64_t hash = FNV1A_64_OFFSET;
    for (size_t i = 0; i < len; ++i) {
        hash ^= bytes[i];
        hash *= FNV1A_64_PRIME;
    }
    return hash;
}

static size_t hash_target(const scan_target_t *target, size_t capacity)
{
    uint64_t key = scan_target_key(target);
    return (size_t)(fnv1a_64(&key, sizeof key) % capacity);
}

static int entry_matches(const scan_target_hashset_entry_t *entry, const scan_target_t *target)
{
    return entry->target.port == target->port &&
           memcmp(entry->target.ip, target->ip, 4) == 0;
}

int scan_target_hashset_init(scan_target_hashset_t *set, size_t capacity)
{
    if (set == NULL || capacity == 0)
        return 1;

    set->buckets = calloc(capacity, sizeof *set->buckets);
    if (set->buckets == NULL) {
        set->capacity = 0;
        return 1;
    }

    set->capacity = capacity;
    return 0;
}

int scan_target_hashset_put(scan_target_hashset_t *set, const scan_target_t *target)
{
    if (set == NULL || target == NULL || set->capacity == 0)
        return 0;

    size_t index = hash_target(target, set->capacity);
    for (scan_target_hashset_entry_t *entry = set->buckets[index]; entry; entry = entry->next)
        if (entry_matches(entry, target))
            return 0;

    scan_target_hashset_entry_t *entry = calloc(1, sizeof *entry);
    if (entry == NULL)
        return 0;

    entry->target = *target;
    entry->next = set->buckets[index];
    set->buckets[index] = entry;
    return 1;
}

int scan_target_hashset_get(scan_target_hashset_t *set, scan_target_t *target)
{
    return scan_target_hashset_exists(set, target);
}

int scan_target_hashset_exists(const scan_target_hashset_t *set, const scan_target_t *target)
{
    if (set == NULL || target == NULL || set->capacity == 0)
        return 0;

    size_t index = hash_target(target, set->capacity);
    for (const scan_target_hashset_entry_t *entry = set->buckets[index]; entry; entry = entry->next)
        if (entry_matches(entry, target))
            return 1;
    return 0;
}

int scan_target_hashset_discard(scan_target_hashset_t *set, const scan_target_t *target)
{
    if (set == NULL || target == NULL || set->capacity == 0)
        return 0;

    size_t index = hash_target(target, set->capacity);
    scan_target_hashset_entry_t **link = &set->buckets[index];
    while (*link) {
        scan_target_hashset_entry_t *entry = *link;
        if (entry_matches(entry, target)) {
            *link = entry->next;
            free(entry);
            return 1;
        }
        link = &entry->next;
    }
    return 0;
}

void scan_target_hashset_clear(scan_target_hashset_t *set)
{
    if (set == NULL)
        return;

    if (set->buckets != NULL) {
        for (size_t i = 0; i < set->capacity; ++i) {
            scan_target_hashset_entry_t *entry = set->buckets[i];
            while (entry) {
                scan_target_hashset_entry_t *next = entry->next;
                free(entry);
                entry = next;
            }
        }
        free(set->buckets);
        set->buckets = NULL;
    }
    set->capacity = 0;
}
