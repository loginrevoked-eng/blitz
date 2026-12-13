#ifndef ARP_H
#define ARP_H

#include <stddef.h>
#include <stdint.h>

struct arp_cache_entry_t
{
    uint8_t ip;
    uint8_t mac[6];
};

struct arp_cache_node_t
{
    uint32_t key;
    struct arp_cache_entry_t value;
    struct arp_cache_node_t *next;
};

struct arp_cache_t
{
    struct arp_cache_node_t **buckets;
    size_t capacity;
};

int arp_cache_init(struct arp_cache_t *cache, size_t capacity);
int arp_cache_set(struct arp_cache_t *cache, uint32_t key, struct arp_cache_entry_t value);
int arp_cache_get(struct arp_cache_t *cache, uint32_t key, struct arp_cache_entry_t *out);
void arp_cache_clear(struct arp_cache_t *cache);

#endif // ARP_H
