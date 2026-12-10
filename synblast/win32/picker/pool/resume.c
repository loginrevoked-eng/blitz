#include "picker_internal.h"
#include "../bucket/deser.h"
#include "../json/json.h"
#include "../json/value.h"
#include <stdlib.h>
#include <string.h>

static void json_map_set_owned(json_value_t *map, const char *key, json_value_t *value)
{
    if (value == NULL)
        return;
    json_value_set(map, key, value);
    free(value);
}

picker_error_t picker_resume_state(picker_t *picker, const char *buffer, uint32_t len)
{
    picker_state_t *state = picker_state(picker);
    if (state == NULL || buffer == NULL || len == 0)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    if (memchr(buffer, '\0', len) != NULL)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    char *json = malloc((size_t)len + 1);
    bucket_list_t *loaded = bucket_list_new();
    if (json == NULL || loaded == NULL) {
        free(json);
        bucket_list_free(loaded);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    memcpy(json, buffer, len);
    json[len] = '\0';

    uint32_t saved_width = 0;
    int valid = picker_bucket_list_from_json(json, loaded, &saved_width) &&
        saved_width == picker->bucket_width;
    free(json);
    for (size_t i = 0; valid && i < loaded->len; ++i) {
        bucket_t *bucket = &loaded->buckets[i];
        uint64_t end = (uint64_t)bucket->start + bucket->width - 1;
        uint64_t domain = (uint64_t)bucket->width *
            (picker->ports.len == 0 ? 1u : picker->ports.len);
        if (bucket->width == 0 || end > UINT32_MAX ||
            bucket->start < state->universe.start || end > state->universe.end ||
            domain == 0 || domain > UINT32_MAX || bucket->permutation_current >= domain)
            valid = 0;
        bucket->expires_at = 1;
    }
    if (!valid) {
        bucket_list_free(loaded);
        return picker_set_error(picker, PICKER_ERROR_INVALID_RESUME_STATE);
    }

    AcquireSRWLockExclusive(&state->lock);
    bucket_list_t *old = state->eligible;
    state->eligible = loaded;
    state->cooldown->len = 0;
    ReleaseSRWLockExclusive(&state->lock);
    bucket_list_free(old);
    WakeAllConditionVariable(&state->eligible_nonempty);
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_dump_state(picker_t *picker, char *out, uint32_t cap)
{
    picker_state_t *state = picker_state(picker);
    if (state == NULL || out == NULL || cap == 0)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    out[0] = '\0';

    json_value_t *root = json_value_new(JSON_VALUE_MAP, NULL);
    json_value_t *buckets = json_value_new(JSON_VALUE_ARRAY, NULL);
    json_value_t *width = json_value_new_unsigned_int(picker->bucket_width);
    json_value_t *flags = json_value_new_unsigned_int((uint32_t)picker->flags);
    char *cidr_text = picker->cidr_text == NULL ? NULL : _strdup(picker->cidr_text);
    json_value_t *cidr = cidr_text == NULL ? NULL : json_value_new_string(cidr_text);
    if (root == NULL || buckets == NULL || width == NULL || flags == NULL || cidr == NULL) {
        if (cidr == NULL)
            free(cidr_text);
        json_value_free(root);
        json_value_free(buckets);
        json_value_free(width);
        json_value_free(flags);
        json_value_free(cidr);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    int ok;
    AcquireSRWLockExclusive(&state->lock);
    ok = picker_bucket_list_as_value(state->eligible, buckets) &&
        picker_bucket_list_as_value(state->cooldown, buckets);
    ReleaseSRWLockExclusive(&state->lock);
    if (!ok) {
        json_value_free(root);
        json_value_free(buckets);
        json_value_free(width);
        json_value_free(flags);
        json_value_free(cidr);
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    }
    json_map_set_owned(root, "cidr", cidr);
    json_map_set_owned(root, "flags", flags);
    json_map_set_owned(root, "bucket_width", width);
    json_map_set_owned(root, "buckets", buckets);
    char *json = json_value_to_json(root);
    json_value_free(root);
    if (json == NULL)
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    size_t needed = strlen(json) + 1;
    if (needed > cap) {
        free(json);
        return picker_set_error(picker, PICKER_ERROR_BUFFER_TOO_SMALL);
    }
    memcpy(out, json, needed);
    free(json);
    return picker_set_error(picker, PICKER_OK);
}
