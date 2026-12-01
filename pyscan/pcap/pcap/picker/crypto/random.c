#include "random.h"

#include <windows.h>
#include <bcrypt.h>
#include <stdlib.h>

static uint64_t random_value(void)
{
    uint64_t value;
    if (BCryptGenRandom(NULL, (PUCHAR)&value, sizeof value,
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        abort();
    return value;
}

uint64_t random_u64(uint64_t lower, uint64_t upper)
{
    if (lower > upper)
        abort();

    uint64_t range = upper - lower + 1;
    if (range == 0)
        return random_value();

    uint64_t threshold = -range % range;
    uint64_t value;
    do {
        value = random_value();
    } while (value < threshold);

    return lower + value % range;
}

uint32_t feistel_seed(void)
{
    return random_u64(0, UINT32_MAX);
}
