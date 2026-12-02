#define _CRT_RAND_S
#include "fnv.h"

#include <stdlib.h>
#include <windows.h>

#define FNV_OFFSET_BASIS_32 2166136261U
#define FNV_PRIME_32        16777619U

static uint32_t g_seed = 0;

void fnv_init_seed(void)
{
    unsigned int val = 0;
    if (rand_s(&val) == 0) {
        g_seed = (uint32_t)val;
    } else {
        g_seed = (uint32_t)GetTickCount64() ^ GetCurrentProcessId();
    }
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
