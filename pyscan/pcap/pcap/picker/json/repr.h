#ifndef JSON_VALUE_REPR_H
#define JSON_VALUE_REPR_H

#include "value.h"

/* returns a heap-allocated representation. the caller must free it. */
char *json_value_repr(const json_value_t *value);

#endif
