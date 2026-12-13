#ifndef PICKER_INTERNAL_H
#define PICKER_INTERNAL_H

#include "../../posix_sync.h"
#include "../picker.h"
#include "../bucket/bucket.h"
typedef struct {
    cidr_range_t universe;
    bucket_list_t *eligible;
    bucket_list_t *cooldown;
    SRWLOCK lock;
    CONDITION_VARIABLE eligible_nonempty;
    CONDITION_VARIABLE cooldown_nonempty;
    HANDLE cooldown_worker;
    int stop;
    uint64_t total_ips;
} picker_state_t;

static inline picker_error_t picker_set_error(picker_t *picker, picker_error_t error)
{
    if (picker != NULL)
        picker->error = error;
    return error;
}

picker_state_t *picker_state(picker_t *picker);
const picker_state_t *picker_const_state(const picker_t *picker);

#endif
