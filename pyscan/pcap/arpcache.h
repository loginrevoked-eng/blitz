#ifndef ARPCACHE_H
#define ARPCACHE_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define ARP_MAC_LEN 6

struct arp_cache_entry_t {
    uint32_t ip;
    uint8_t mac[ARP_MAC_LEN];
    unsigned char accessible;
    unsigned char seen;
    unsigned char same_lan;
};

struct arp_cache_node_t {
    uint32_t key;
    struct arp_cache_entry_t value;
    struct arp_cache_node_t *next;
};

struct arp_cache_t {
    struct arp_cache_node_t **buckets;
    size_t capacity;
};

static inline size_t arp_cache_hash(uint32_t key)
{
    return (size_t)(key * 2654435761u);
}

static inline struct arp_cache_t *arp_cache_new(size_t capacity)
{
    if (capacity == 0)
        return NULL;

    struct arp_cache_t *cache = (struct arp_cache_t *)malloc(sizeof(*cache));
    if (cache == NULL)
        return NULL;

    cache->buckets = (struct arp_cache_node_t **)calloc(capacity, sizeof(*cache->buckets));
    cache->capacity = capacity;
    if (cache->buckets == NULL) {
        free(cache);
        return NULL;
    }
    return cache;
}

static inline int arp_cache_set(struct arp_cache_t *cache, uint32_t key, struct arp_cache_entry_t value)
{
    if (cache == NULL || cache->capacity == 0)
        return 0;

    size_t index = arp_cache_hash(key) % cache->capacity;
    for (struct arp_cache_node_t *node = cache->buckets[index]; node != NULL;
         node = node->next) {
        if (node->key == key) {
            node->value = value;
            return 1;
        }
    }

    struct arp_cache_node_t *node = (struct arp_cache_node_t *)calloc(1, sizeof(*node));
    if (node == NULL)
        return 0;

    node->key = key;
    node->value = value;
    node->next = cache->buckets[index];
    cache->buckets[index] = node;
    return 1;
}

static inline struct arp_cache_entry_t *arp_cache_get(struct arp_cache_t *cache, uint32_t key)
{
    if (cache == NULL || cache->capacity == 0)
        return NULL;

    size_t index = arp_cache_hash(key) % cache->capacity;
    for (struct arp_cache_node_t *node = cache->buckets[index]; node != NULL;
         node = node->next) {
        if (node->key == key)
            return &node->value;
    }
    return NULL;
}

static inline int arp_cache_remove(struct arp_cache_t *cache, uint32_t key)
{
    if (cache == NULL || cache->capacity == 0)
        return 0;

    size_t index = arp_cache_hash(key) % cache->capacity;
    struct arp_cache_node_t **link = &cache->buckets[index];
    while (*link != NULL) {
        struct arp_cache_node_t *node = *link;
        if (node->key == key) {
            *link = node->next;
            free(node);
            return 1;
        }
        link = &node->next;
    }
    return 0;
}

static inline void arp_cache_free(struct arp_cache_t *cache)
{
    if (cache == NULL)
        return;

    for (size_t i = 0; i < cache->capacity; ++i) {
        struct arp_cache_node_t *node = cache->buckets[i];
        while (node != NULL) {
            struct arp_cache_node_t *next = node->next;
            free(node);
            node = next;
        }
    }
    free(cache->buckets);
    free(cache);
}

#endif /* ARPCACHE_H */
