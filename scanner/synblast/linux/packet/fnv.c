#include <stdint.h>
#define _CRT_RAND_S
#include "fnv.h"

#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/random.h>

#define FNV_OFFSET_BASIS_32 2166136261U
#define FNV_PRIME_32        16777619U

static uint32_t g_seed = 0;

static uint32_t pack_u32_xor(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t out = 0;

    uint32_t i = 0;
    for (; i + 4 <= len; i += 4) {
        uint32_t word = ((uint32_t)p[i]     << 24) |
                        ((uint32_t)p[i + 1] << 16) |
                        ((uint32_t)p[i + 2] << 8)  |
                        ((uint32_t)p[i + 3]);
        out ^= word;
    }

    uint32_t tail = 0;
    for (uint32_t rem = 0; i + rem < len; rem++) {
        tail |= (uint32_t)p[i + rem] << (24 - rem * 8);
    }

    return out ^ tail;
}

void fnv_init_seed(const void *data, uint32_t len)
{
    if (data != NULL && len > 0) {
        g_seed = pack_u32_xor(data, len);
        return;
    }

    uint32_t val = 0;
    if (getrandom(&val, sizeof(val), 0) == (ssize_t)sizeof(val)) g_seed = val;
    else { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); g_seed = (uint32_t)ts.tv_nsec ^ (uint32_t)ts.tv_sec ^ (uint32_t)getpid(); }
}


uint32_t fnv1a_32_seeded(uint32_t seed, const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t h = FNV_OFFSET_BASIS_32 ^ seed;

    for (size_t i = 0; i < len; i++) {
        h ^= bytes[i];
        h *= FNV_PRIME_32;
    }

    /* Final avalanche mix so upper and lower bits diffuse evenly */
    h ^= h >> 16;
    h *= 0x85ebca6bU;
    h ^= h >> 13;

    return h;
}

uint32_t fnv1a_32(const void *data, size_t len)
{
    return fnv1a_32_seeded(g_seed, data, len);
}
