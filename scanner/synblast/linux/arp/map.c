#include "map.h"
#include <stdlib.h>

static inline size_t arp_cache_hash(uint32_t key)
{
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 4; i++)
    {
        hash ^= (key & 0xFFu);
        hash *= 16777619u;
        key >>= 8;
    }
    return (size_t)hash;
}


int arp_cache_init(struct arp_cache_t *cache, size_t capacity)
{
    if (cache == NULL || capacity == 0)
        return 1;

    cache->buckets = (struct arp_cache_node_t **)calloc(capacity, sizeof(*cache->buckets));
    if (cache->buckets == NULL) {
        cache->capacity = 0;
        return 1;
    }

    cache->capacity = capacity;
    return 0;
}

int arp_cache_set(struct arp_cache_t *cache, uint32_t key, struct arp_cache_entry_t value)
{
    if (cache == NULL || cache->buckets == NULL || cache->capacity == 0)
        return 1;

    size_t index = arp_cache_hash(key) % cache->capacity;
    for (struct arp_cache_node_t *node = cache->buckets[index]; node != NULL;
         node = node->next) {
        if (node->key == key) {
            node->value = value;
            return 0;
        }
    }

    struct arp_cache_node_t *node = (struct arp_cache_node_t *)calloc(1, sizeof(*node));
    if (node == NULL)
        return 1;

    node->key = key;
    node->value = value;
    node->next = cache->buckets[index];
    cache->buckets[index] = node;
    return 0;
}

int arp_cache_get(struct arp_cache_t *cache, uint32_t key, struct arp_cache_entry_t *out)
{
    if (cache == NULL || cache->buckets == NULL || cache->capacity == 0 || out == NULL)
        return 1;

    size_t index = arp_cache_hash(key) % cache->capacity;
    for (struct arp_cache_node_t *node = cache->buckets[index]; node != NULL;
         node = node->next) {
        if (node->key == key) {
            *out = node->value;
            return 0;
        }
    }

    return 1;
}

void arp_cache_clear(struct arp_cache_t *cache)
{
    if (cache == NULL || cache->buckets == NULL)
        return;

    for (size_t i = 0; i < cache->capacity; i++) {
        struct arp_cache_node_t *node = cache->buckets[i];
        while (node != NULL) {
            struct arp_cache_node_t *next = node->next;
            free(node);
            node = next;
        }
    }

    free(cache->buckets);
    cache->buckets = NULL;
    cache->capacity = 0;
}
