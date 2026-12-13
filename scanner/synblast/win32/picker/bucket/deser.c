#include "deser.h"

#include <stdlib.h>
#include <string.h>

#include "../addr/cidr.h"
#include "../json/crud.h"
#include "../json/json.h"
#include "../json/value.h"
static int picker_bucket_as_value(const bucket_t *bucket, json_value_t *value)
{
    char start_buffer[16];
    if (!ipv4_repr(bucket->start, start_buffer, sizeof start_buffer))
        return 0;
    char *start_text = _strdup(start_buffer);
    json_value_t *start = start_text == NULL ? NULL : json_value_new_string(start_text);
    json_value_t *width = json_value_new_unsigned_int(bucket->width);
    json_value_t *seed = json_value_new_unsigned_int(bucket->permutation_seed);
    json_value_t *current = json_value_new_unsigned_int(bucket->permutation_current);
    if (start == NULL || width == NULL || seed == NULL || current == NULL) {
        if (start == NULL)
            free(start_text);
        json_value_free(start);
        json_value_free(width);
        json_value_free(seed);
        json_value_free(current);
        return 0;
    }
    json_value_set(value, "start", start);
    json_value_set(value, "width", width);
    json_value_set(value, "permutation_seed", seed);
    json_value_set(value, "permutation_current", current);
    free(start);
    free(width);
    free(seed);
    free(current);
    return 1;
}

int picker_bucket_list_as_value(bucket_list_t *buckets, json_value_t *value)
{
    if (buckets == NULL || value == NULL)
        return 0;
    for (size_t i = 0; i < buckets->len; ++i) {
        json_value_t *entry = json_value_new(JSON_VALUE_MAP, NULL);
        if (entry == NULL)
            return 0;
        if (!picker_bucket_as_value(&buckets->buckets[i], entry) ||
            json_value_append(value, entry) == NULL) {
            json_value_free(entry);
            return 0;
        }
        free(entry);
    }
    return 1;
}

static int picker_bucket_from_value(json_value_t *value, bucket_t *bucket)
{
    if (!json_value_is_map(value))
        return 0;
    json_value_t *start_value = json_value_get(value, "start");
    json_value_t *width_value = json_value_get(value, "width");
    json_value_t *end_value = json_value_get(value, "end");
    json_value_t *seed = json_value_get(value, "permutation_seed");
    json_value_t *current = json_value_get(value, "permutation_current");
    const char *start_text = json_value_as_string(start_value);
    if (start_text == NULL || seed == NULL || current == NULL ||
        seed->kind != JSON_VALUE_UNSIGNED_INT || current->kind != JSON_VALUE_UNSIGNED_INT)
        return 0;
    cidr_range_t start_range;
    if (!parse_cidr(&start_range, start_text))
        return 0;
    uint64_t width = 0;
    if (width_value != NULL && width_value->kind == JSON_VALUE_UNSIGNED_INT) {
        width = json_value_as_unsigned_int(width_value);
    } else if (end_value != NULL) {
        const char *end_text = json_value_as_string(end_value);
        cidr_range_t end_range;
        if (end_text != NULL && parse_cidr(&end_range, end_text) &&
            end_range.start >= start_range.start)
            width = (uint64_t)end_range.start - start_range.start + 1;
    }
    if (width == 0 || width > UINT32_MAX ||
        (uint64_t)start_range.start + width - 1 > UINT32_MAX) {
        return 0;
    }
    *bucket = bucket_new(json_value_as_unsigned_int(seed),
        json_value_as_unsigned_int(current), start_range.start, (uint32_t)width);
    return 1;
}

static int picker_bucket_list_from_value(json_value_t *value, bucket_list_t *buckets)
{
    if (!json_value_is_array(value))
        return 0;
    size_t len = json_value_len(value);
    for (size_t i = 0; i < len; ++i) {
        bucket_t bucket;
        if (!picker_bucket_from_value(json_value_at(value, i), &bucket) ||
            !bucket_list_push(buckets, bucket))
            return 0;
    }
    return 1;
}

int picker_bucket_list_from_json(const char *json, bucket_list_t *buckets, uint32_t *bucket_width)
{
    if (json == NULL || buckets == NULL)
        return 0;
    json_value_t *root = json_value_new_null();
    if (root == NULL)
        return 0;
    int ok = json_value_parse_json(root, json);
    json_value_t *entries = ok ? json_value_get(root, "buckets") : NULL;
    json_value_t *width = ok ? json_value_get(root, "bucket_width") : NULL;
    if (entries == NULL || (bucket_width != NULL &&
        (width == NULL || width->kind != JSON_VALUE_UNSIGNED_INT))) {
        ok = 0;
    } else {
        ok = picker_bucket_list_from_value(entries, buckets);
        if (ok && bucket_width != NULL)
            *bucket_width = json_value_as_unsigned_int(width);
    }
    json_value_free(root);
    return ok;
}
