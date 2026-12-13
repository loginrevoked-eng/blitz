#ifndef JSON_VALUE_JSON_H
#define JSON_VALUE_JSON_H

#include "value.h"

/* serializes a top-level array, list, or map. returns an allocated string;
 * the caller must free it. returns NULL for invalid/unsupported values. */
char *json_value_to_json(const json_value_t *value);

/* parse into a fresh json_value_new(JSON_VALUE_NULL, NULL) destination. returns 1 on
 * success. the JSON literal null is stored as JSON_VALUE_NULL. release it with
 * json_value_free(json). */
int json_value_parse_json(json_value_t *json, const char *jsonstr);

#endif
