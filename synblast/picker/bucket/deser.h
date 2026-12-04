#ifndef BUCKET_DESER_H
#define BUCKET_DESER_H

#include "bucket.h"
#include "../json/value.h"

int picker_bucket_list_as_value(bucket_list_t *buckets, json_value_t *value);
int picker_bucket_list_from_json(const char *json, bucket_list_t *buckets, uint32_t *bucket_width);

#endif
