#ifndef JSON_VALUE_MAP_H
#define JSON_VALUE_MAP_H

#include <stddef.h>

#include "value.h"

typedef struct json_value_map_entry_t {
    char *key;
    json_value_t value;
    struct json_value_map_entry_t *next;
} json_value_map_entry_t;

typedef struct json_value_map_t {
    json_value_map_entry_t **buckets;
    size_t capacity;
} json_value_map_t;


typedef struct {
    const char *start;
    size_t len;
}json_value_string_view;

json_value_map_t *json_value_map_new(size_t capacity);
int json_value_map_set(json_value_map_t *map, const char *key, json_value_t value);
json_value_t *json_value_map_get(json_value_map_t *map, const char *key);
void json_value_map_free(json_value_map_t *map);
size_t json_value_map_len(json_value_map_t *map);

#endif
