#ifndef PICKER_H
#define PICKER_H

#include <stddef.h>
#include <stdint.h>
#include "addr/cidr.h"
#include "bucket/bucket.h"
#include "pool/portlist.h"

typedef enum {
    PICKER_OK = 0,
    PICKER_ERROR_INVALID_ARGUMENT,
    PICKER_ERROR_INVALID_STATE,
    PICKER_ERROR_OUT_OF_MEMORY,
    PICKER_ERROR_INVALID_CIDR,
    PICKER_ERROR_INVALID_RESUME_STATE,
    PICKER_ERROR_BUFFER_TOO_SMALL,
    PICKER_ERROR_STOPPED,
    PICKER_ERROR_EXHAUSTED,
    PICKER_ERROR_BEOL_CALLBACK
} picker_error_t;

typedef uint32_t (*picker_beol_cb_t)(bucket_list_t *buckets, void *userdata);

typedef enum
{
    PICKER_FLAG_NONE = 0,
    PICKER_EXCLUDE_PRIVATE_RANGES = 1 << 0
} picker_flags_t;

typedef struct {
    void *state;
    char *cidr_text;
    portlist_t ports;
    uint32_t bucket_width;
    uint32_t cooldown_ms;
    picker_flags_t flags;
    int bucket_width_set;
    int cooldown_set;
    picker_error_t error;
    picker_beol_cb_t beol_cb;
    void *beol_userdata;
} picker_t;

picker_error_t picker_set_cidr(picker_t *picker, const char *cidr_text);
picker_error_t picker_set_bucket_width(picker_t *picker, uint32_t bucket_width);
picker_error_t picker_set_cooldown(picker_t *picker, uint32_t cooldown_ms);
picker_error_t picker_set_ports(picker_t *picker, const uint16_t *ports, uint32_t ports_len);
picker_error_t picker_add_port(picker_t *picker, uint16_t port);
picker_error_t picker_set_flags(picker_t *picker, picker_flags_t flags);
picker_error_t picker_add_beol_cb(picker_t *picker, picker_beol_cb_t callback,
                                  void *userdata);
picker_error_t picker_get_error(const picker_t *picker);
char *picker_error_to_string(picker_error_t error);
picker_error_t picker_resume_state(picker_t *picker, const char *buffer, uint32_t len);
picker_error_t picker_init(picker_t *picker);
picker_error_t picker_pick(picker_t *picker, ipv4_t *out_ip, uint16_t *out_port);
picker_error_t picker_dump_state(picker_t *picker, char *out, uint32_t cap);
void picker_stop(picker_t *picker);
void picker_clear(picker_t *picker);
unsigned int picker_get_length(const picker_t *picker);
char *picker_config_highlight(const picker_t *picker);

#endif
