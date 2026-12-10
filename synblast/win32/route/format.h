#ifndef FORMAT_H
#define FORMAT_H

#include "types.h"
#include <stddef.h>

int route_sprintf(const struct route_t *r, char *out, size_t len);

#endif // FORMAT_H
