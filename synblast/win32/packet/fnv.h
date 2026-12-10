#ifndef FNV_H
#define FNV_H

#include <stddef.h>
#include <stdint.h>

void fnv_init_seed(const void *data, uint32_t len);
uint32_t fnv1a_32(const void *data, size_t len);
uint32_t fnv1a_32_seeded(uint32_t seed, const void *data, size_t len);

#endif
