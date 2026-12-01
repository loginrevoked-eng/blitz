#ifndef JSON_VALUE_H
#define JSON_VALUE_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    JSON_VALUE_FALSE,
    JSON_VALUE_TRUE
} json_value_bool_t;

typedef enum {
    JSON_VALUE_NULL,
    JSON_VALUE_BOOL,
    JSON_VALUE_INT,
    JSON_VALUE_UNSIGNED_INT,
    JSON_VALUE_LONG,
    JSON_VALUE_FLOAT,
    JSON_VALUE_DOUBLE,
    JSON_VALUE_STRING,
    JSON_VALUE_POINTER,
    JSON_VALUE_LIST,
    JSON_VALUE_ARRAY,
    JSON_VALUE_MAP
} json_value_kind_t;

typedef struct json_value_t json_value_t;
typedef struct json_value_node_t json_value_node_t;
typedef struct json_value_map_t json_value_map_t;
typedef struct json_value_array_t json_value_array_t;

typedef void (*json_value_free_func_t)(json_value_t *v);

struct json_value_t {
    json_value_kind_t kind;
    json_value_free_func_t free;

    union {
        int _int;
        uint32_t _unsigned_int;
        long _long;
        float _float;
        double _double;
        char *str;
        void *ptr;
        json_value_bool_t _bool;
        json_value_node_t *list;
        json_value_map_t *map;
        json_value_array_t *array;
    };
};

struct json_value_node_t {
    json_value_t value;
    json_value_node_t *next;
};

struct json_value_array_t {
    json_value_t *values;
    size_t len;
};

json_value_t *json_value_new(json_value_kind_t kind, json_value_free_func_t free_f);
void json_value_free(json_value_t *value);
void json_value_deep_free(json_value_t *value);
void json_value_clear(json_value_t *value);

json_value_t *json_value_append(json_value_t *container, json_value_t *element);
size_t json_value_len(json_value_t *container);

void json_value_set(json_value_t *map_v, const char *key, json_value_t *val);
json_value_t *json_value_get(json_value_t *map_v, const char *key);



json_value_t *json_value_new_int(int value);
json_value_t *json_value_new_unsigned_int(uint32_t value);
json_value_t *json_value_new_long(long value);
json_value_t *json_value_new_float(float value);
json_value_t *json_value_new_double(double value);
json_value_t *json_value_new_bool(json_value_bool_t value);
json_value_t *json_value_new_string(char *value);
json_value_t *json_value_new_pointer(void *value);
json_value_t *json_value_new_null(void);


int json_value_is_map(json_value_t *value);
int json_value_is_array(json_value_t *arr);
json_value_t *json_value_at(json_value_t *container, size_t index);
#endif
