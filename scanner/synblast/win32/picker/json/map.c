#include "map.h"
#include <stdlib.h>
#include <string.h>




json_value_string_view json_value_string_view_new(const char *start, size_t len)
{
    json_value_string_view view;
    view.start = start;
    view.len = len;
    return view;
}

static unsigned long hash(const char *key)
{
    unsigned long h = 5381;
    int c;

    while ((c = *key++))
        h = ((h << 5) + h) + c;

    return h;
}


static unsigned long hash_v(json_value_string_view key)
{
    unsigned long h = 5381;
    for (size_t i = 0; i < key.len; i++)
        h = ((h << 5) + h) + (unsigned char)key.start[i];
    return h;
}

static int key_equal_v(const char *key, json_value_string_view view)
{
    return strlen(key) == view.len && memcmp(key, view.start, view.len) == 0;
}

json_value_t *json_value_map_get_view(json_value_map_t *map, json_value_string_view key)
{
    if (!map || !key.start || !map->capacity)
        return NULL;

    size_t index = hash_v(key) % map->capacity;

    for (json_value_map_entry_t *entry = map->buckets[index]; entry; entry = entry->next)
        if (key_equal_v(entry->key, key))
            return &entry->value;

    return NULL;
}


json_value_map_t *json_value_map_new(size_t capacity)
{
    json_value_map_t *map = malloc(sizeof(json_value_map_t));

    if (!capacity)
        return NULL;

    if (!map)
        return NULL;

    map->buckets = calloc(capacity, sizeof(json_value_map_entry_t *));
    map->capacity = capacity;

    if (!map->buckets) {
        free(map);
        return NULL;
    }

    return map;
}

size_t json_value_map_len(json_value_map_t *map)
{
    if (!map)
        return 0;

    size_t len = 0;

    for (size_t i = 0; i < map->capacity; i++)
        for (json_value_map_entry_t *entry = map->buckets[i]; entry; entry = entry->next)
            len++;

    return len;
}

int json_value_map_set(json_value_map_t *map, const char *key, json_value_t value)
{
    if (!map || !key || !map->capacity) return 0;
    size_t index = hash(key) % map->capacity;
    json_value_map_entry_t *entry = map->buckets[index];

    while (entry) {
        if (strcmp(entry->key, key) == 0) {
            entry->value = value;
            return 1;
        }

        entry = entry->next;
    }

    entry = malloc(sizeof(json_value_map_entry_t));

    if (!entry)
        return 0;

    entry->key = strdup(key);
    if (!entry->key) { free(entry); return 0; }
    entry->value = value;
    entry->next = map->buckets[index];

    map->buckets[index] = entry;
    return 1;
}

json_value_t *json_value_map_get(json_value_map_t *map, const char *key)
{
    size_t index = hash(key) % map->capacity;
    json_value_map_entry_t *entry = map->buckets[index];

    while (entry) {
        if (strcmp(entry->key, key) == 0)
            return &entry->value;

        entry = entry->next;
    }

    return NULL;
}

void json_value_map_free(json_value_map_t *map)
{
    if (!map)
        return;

    for (size_t i = 0; i < map->capacity; i++) {
        json_value_map_entry_t *entry = map->buckets[i];

        while (entry) {
            json_value_map_entry_t *next = entry->next;
            free(entry->key);
            json_value_clear(&entry->value);
            free(entry);
            entry = next;
        }
    }

    free(map->buckets);
    free(map);
}
