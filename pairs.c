#include "pairs.h"

static const auth_pair_t auth_pairs[] = {
    { "abel", "abeliscool_af" }
};

void pairs_for_all(pairs_callback_t callback, void *userdata)
{
    if (!callback)
        return;

    for (size_t i = 0; i < sizeof(auth_pairs) / sizeof(auth_pairs[0]); ++i)
        callback(&auth_pairs[i], userdata);
}
