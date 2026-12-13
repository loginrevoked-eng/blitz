#ifndef CRYPTO_RANDOM_H
#define CRYPTO_RANDOM_H

#include <stdint.h>

uint64_t random_u64(uint64_t lower, uint64_t upper);
uint32_t feistel_seed(void);

#endif
