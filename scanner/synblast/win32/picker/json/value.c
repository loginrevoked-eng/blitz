#include "value.h"
#include "map.h"
#include <stdlib.h>


static int append_list(json_value_t *list, json_value_t *element);
static int append_array(json_value_t *array, json_value_t *element);

json_value_t *json_value_new(json_value_kind_t kind, json_value_free_func_t free_f)
{
    json_value_t *value = calloc(1, sizeof(json_value_t));
    if (!value)
        return NULL;

    value->kind = kind;
    value->free = free_f;

    switch (kind) {
        case JSON_VALUE_LIST:
            value->list = NULL;   /* empty list */
            break;

        case JSON_VALUE_ARRAY:
            value->array = calloc(1, sizeof(json_value_array_t));
            if (!value->array) {
                free(value);
                return NULL;
            }
            break;

        case JSON_VALUE_MAP:
            value->map = json_value_map_new(16);
            if (!value->map) {
                free(value);
                return NULL;
            }
            break;

        default:
            break;
    }

    return value;
}

json_value_t *json_value_append(json_value_t *container, json_value_t *element)
{
    if (!container)
        return NULL;

    if (container->kind != JSON_VALUE_LIST && container->kind != JSON_VALUE_ARRAY)
        return NULL;

    json_value_t *created = NULL;
    if (!element) {
        element = created = json_value_new(JSON_VALUE_NULL, NULL);
        if (!element)
            return NULL;
    }

    int ok = container->kind == JSON_VALUE_LIST
        ? append_list(container, element)
        : append_array(container, element);

    if (!ok) {
        free(created);   /* free(NULL) is fine */
        return NULL;
    }
    return container;
}

static int append_list(json_value_t *list, json_value_t *element)
{
    json_value_node_t *node = calloc(1, sizeof(json_value_node_t));
    if (!node)
        return 0;

    node->value = *element;

    if (!list->list) {
        list->list = node;
    } else {
        json_value_node_t *current = list->list;
        while (current->next)
            current = current->next;
        current->next = node;
    }

    return 1;
}

static int append_array(json_value_t *array, json_value_t *element)
{
    if (!array->array) {
        array->array = calloc(1, sizeof(json_value_array_t));
        if (!array->array)
            return 0;
    }

    json_value_array_t *a = array->array;

    json_value_t *values = realloc(a->values, (a->len + 1) * sizeof(json_value_t));
    if (!values)
        return 0;

    a->values = values;
    a->values[a->len++] = *element;
    return 1;
}

size_t json_value_len(json_value_t *container)
{
    if (!container)
        return 0;

    switch (container->kind) {
        case JSON_VALUE_LIST: {
            size_t len = 0;

            for (json_value_node_t *node = container->list; node; node = node->next)
                len++;

            return len;
        }

        case JSON_VALUE_ARRAY:
            return container->array ? container->array->len : 0;

        case JSON_VALUE_MAP:
            return container->map ? json_value_map_len(container->map) : 0;

        default:
            return 0;
    }
}

void json_value_set(json_value_t *map_v, const char *key, json_value_t *val)
{
    if (!map_v || map_v->kind != JSON_VALUE_MAP || !map_v->map || !key || !val)
        return;

    json_value_map_set(map_v->map, key, *val);
}

json_value_t *json_value_get(json_value_t *map_v, const char *key)
{
    if (!map_v || map_v->kind != JSON_VALUE_MAP || !map_v->map || !key)
        return NULL;

    return json_value_map_get(map_v->map, key);
}





json_value_t *json_value_new_int(int value)
{
    json_value_t *v = json_value_new(JSON_VALUE_INT, NULL);
    if (v) v->_int = value;
    return v;
}

json_value_t *json_value_new_unsigned_int(uint32_t value)
{
    json_value_t *v = json_value_new(JSON_VALUE_UNSIGNED_INT, NULL);
    if (v) v->_unsigned_int = value;
    return v;
}

json_value_t *json_value_new_long(long value)
{
    json_value_t *v = json_value_new(JSON_VALUE_LONG, NULL);
    if (v) v->_long = value;
    return v;
}

json_value_t *json_value_new_float(float value)
{
    json_value_t *v = json_value_new(JSON_VALUE_FLOAT, NULL);
    if (v) v->_float = value;
    return v;
}

json_value_t *json_value_new_double(double value)
{
    json_value_t *v = json_value_new(JSON_VALUE_DOUBLE, NULL);
    if (v) v->_double = value;
    return v;
}

json_value_t *json_value_new_bool(json_value_bool_t value)
{
    json_value_t *v = json_value_new(JSON_VALUE_BOOL, NULL);
    if (v) v->_bool = value;
    return v;
}

json_value_t *json_value_new_string(char *value)
{
    json_value_t *v = json_value_new(JSON_VALUE_STRING, NULL);
    if (v) v->str = value;
    return v;
}

json_value_t *json_value_new_pointer(void *value)
{
    json_value_t *v = json_value_new(JSON_VALUE_POINTER, NULL);
    if (v) v->ptr = value;
    return v;
}

json_value_t *json_value_new_null(void)
{
    return json_value_new(JSON_VALUE_NULL, NULL);
}


int json_value_is_map(json_value_t *value)
{
    return value->kind == JSON_VALUE_MAP && value->map;
}


int json_value_is_array(json_value_t *arr)
{
    return arr->kind == JSON_VALUE_ARRAY && arr->array;
}


json_value_t *json_value_at(json_value_t *container, size_t index)
{
    if (!container || container->kind != JSON_VALUE_ARRAY || !container->array)
        return NULL;

    json_value_array_t *a = container->array;
    if (index >= a->len)
        return NULL;

    return &a->values[index];
}

void json_value_clear(json_value_t *value)
{
    if (!value) return;

    switch (value->kind) {
        case JSON_VALUE_ARRAY:
            if (value->array) {
                for (size_t i = 0; i < value->array->len; i++)
                    json_value_clear(&value->array->values[i]);
                free(value->array->values);
                free(value->array);
                value->array = NULL;
            }
            break;

        case JSON_VALUE_LIST: {
            json_value_node_t *node = value->list;
            while (node) {
                json_value_node_t *next = node->next;
                json_value_clear(&node->value);
                free(node);
                node = next;
            }
            value->list = NULL;
            break;
        }

        case JSON_VALUE_MAP:
            if (value->map) {
                json_value_map_free(value->map);
                value->map = NULL;
            }
            break;

        case JSON_VALUE_STRING:
            free(value->str);
            value->str = NULL;
            break;

        default:
            break;
    }
}

void json_value_free(json_value_t *value)
{
    if (!value) return;
    if (value->free) {
        value->free(value);
        return;
    }
    json_value_clear(value);
    free(value);
}

void json_value_deep_free(json_value_t *value)
{
    json_value_free(value);
}
