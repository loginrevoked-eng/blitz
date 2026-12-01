#include "bucket.h"

#include <stdlib.h>

bucket_t bucket_new(uint32_t seed, uint32_t current, ipv4_t start, uint32_t width)
{
    return (bucket_t){
        .permutation_seed = seed,
        .permutation_current = current,
        .start = start,
        .width = width,
        .expires_at = 0
    };
}

bucket_list_t *bucket_list_new(void)
{
    bucket_list_t *list = calloc(1, sizeof *list);
    if (list == NULL)
        return NULL;
    list->capacity = 32;
    list->buckets = malloc(list->capacity * sizeof *list->buckets);
    if (list->buckets == NULL) {
        free(list);
        return NULL;
    }
    return list;
}

void bucket_list_free(bucket_list_t *list)
{
    if (list == NULL)
        return;
    free(list->buckets);
    free(list);
}

int bucket_list_is_empty(const bucket_list_t *list)
{
    return list == NULL || list->len == 0;
}

bucket_t *bucket_list_at(bucket_list_t *list, size_t index)
{
    if (list == NULL || index >= list->len)
        return NULL;
    return &list->buckets[index];
}

int bucket_list_push(bucket_list_t *list, bucket_t bucket)
{
    if (list == NULL)
        return 0;
    if (list->len == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 16;
        bucket_t *buckets = realloc(list->buckets, capacity * sizeof *buckets);
        if (buckets == NULL)
            return 0;
        list->buckets = buckets;
        list->capacity = capacity;
    }
    list->buckets[list->len++] = bucket;
    return 1;
}
