#ifndef BUCKET_H
#define BUCKET_H

#include <stddef.h>
#include <stdint.h>
#include "../addr/cidr.h"

typedef struct {
    uint32_t permutation_seed;
    uint32_t permutation_current;
    ipv4_t start;
    uint32_t width;
    uint64_t expires_at;
} bucket_t;

typedef struct {
    bucket_t *buckets;
    size_t len;
    size_t capacity;
} bucket_list_t;

bucket_t bucket_new(uint32_t seed, uint32_t current, ipv4_t start, uint32_t width);
bucket_list_t *bucket_list_new(void);
void bucket_list_free(bucket_list_t *list);
int bucket_list_is_empty(const bucket_list_t *list);
bucket_t *bucket_list_at(bucket_list_t *list, size_t index);
int bucket_list_push(bucket_list_t *list, bucket_t bucket);

#endif
