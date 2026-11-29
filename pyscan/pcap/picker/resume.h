#ifndef POOL_RESUME_H
#define POOL_RESUME_H

#include "picker.h"

int IpPicker_LoadBuckets(IpPicker *picker, const char *json);
char *IpPicker_DumpBuckets(IpPicker *picker, size_t *len);

#endif
