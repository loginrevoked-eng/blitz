#include "crud.h"

json_value_bool_t json_value_as_null(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_NULL ? JSON_VALUE_TRUE : JSON_VALUE_FALSE;
}

json_value_bool_t json_value_as_bool(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_BOOL ? value->_bool : JSON_VALUE_FALSE;
}

int json_value_as_int(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_INT ? value->_int : 0;
}

uint32_t json_value_as_unsigned_int(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_UNSIGNED_INT ? value->_unsigned_int : 0;
}

long json_value_as_long(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_LONG ? value->_long : 0;
}

float json_value_as_float(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_FLOAT ? value->_float : 0.0f;
}

double json_value_as_double(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_DOUBLE ? value->_double : 0.0;
}

const char *json_value_as_string(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_STRING ? value->str : NULL;
}

void *json_value_as_pointer(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_POINTER ? value->ptr : NULL;
}

json_value_node_t *json_value_as_list(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_LIST ? value->list : NULL;
}

json_value_array_t *json_value_as_array(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_ARRAY ? value->array : NULL;
}

json_value_map_t *json_value_as_map(const json_value_t *value)
{
    return value && value->kind == JSON_VALUE_MAP ? value->map : NULL;
}

