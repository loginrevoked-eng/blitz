#ifndef JSON_VALUE_CRUD_H
#define JSON_VALUE_CRUD_H

#include "value.h"

/* typed accessors return the stored field when kinds match, or a zero value
 * otherwise. json_value_as_null reports whether the value has JSON_VALUE_NULL kind. */
json_value_bool_t json_value_as_null(const json_value_t *value);
json_value_bool_t json_value_as_bool(const json_value_t *value);
int json_value_as_int(const json_value_t *value);
uint32_t json_value_as_unsigned_int(const json_value_t *value);
long json_value_as_long(const json_value_t *value);
float json_value_as_float(const json_value_t *value);
double json_value_as_double(const json_value_t *value);
const char *json_value_as_string(const json_value_t *value);
void *json_value_as_pointer(const json_value_t *value);
json_value_node_t *json_value_as_list(const json_value_t *value);
json_value_array_t *json_value_as_array(const json_value_t *value);
json_value_map_t *json_value_as_map(const json_value_t *value);

#endif
