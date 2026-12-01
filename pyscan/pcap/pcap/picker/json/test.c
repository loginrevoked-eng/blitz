#include "repr.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void expect(const json_value_t *value, const char *expected)
{
    char *actual = json_value_repr(value);
    assert(actual != NULL);
    assert(strcmp(actual, expected) == 0);
    free(actual);
}

int main(void)
{
    json_value_t *value = json_value_new_null();
    expect(value, "null");
    json_value_free(value);

    value = json_value_new_int(-42);
    expect(value, "-42");
    json_value_free(value);

    value = json_value_new_bool(JSON_VALUE_TRUE);
    expect(value, "true");
    json_value_free(value);

    value = json_value_new_string("a\n\"b");
    expect(value, "\"a\\n\\\"b\"");
    json_value_free(value);

    value = json_value_new(JSON_VALUE_ARRAY, NULL);
    json_value_t *item = json_value_new_int(7);
    assert(json_value_append(value, item) == value);
    free(item);
    assert(json_value_append(value, NULL) == value);
    expect(value, "[7, null]");
    json_value_free(value);

    value = json_value_new(JSON_VALUE_MAP, NULL);
    item = json_value_new_bool(JSON_VALUE_FALSE);
    json_value_set(value, "ready", item);
    free(item);
    expect(value, "{\"ready\": false}");
    json_value_free(value);
    return 0;
}