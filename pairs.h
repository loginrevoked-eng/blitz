#ifndef PAIRS_H
#define PAIRS_H

#include <stddef.h>

typedef struct {
    const char *user;
    const char *pswd;
} auth_pair_t;

typedef void (*pairs_callback_t)(const auth_pair_t *pair, void *userdata);

void pairs_for_all(pairs_callback_t callback, void *userdata);

#endif
