#include "../picker.h"
#include "picker_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *picker_copy_text(const char *text, uint32_t len)
{
    char *copy = malloc((size_t)len + 1);
    if (copy == NULL)
        return NULL;
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

static picker_error_t picker_require_builder(picker_t *picker)
{
    if (picker == NULL)
        return PICKER_ERROR_INVALID_ARGUMENT;
    return picker_set_error(picker,
        picker->state == NULL ? PICKER_OK : PICKER_ERROR_INVALID_STATE);
}

picker_error_t picker_set_cidr(picker_t *picker, const char *cidr_text)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK || cidr_text == NULL)
        return error != PICKER_OK ? error : picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    size_t len = strlen(cidr_text);
    if (len > UINT32_MAX)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    char *copy = picker_copy_text(cidr_text, (uint32_t)len);
    if (copy == NULL)
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    free(picker->cidr_text);
    picker->cidr_text = copy;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_set_bucket_width(picker_t *picker, uint32_t bucket_width)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK || bucket_width == 0)
        return error != PICKER_OK ? error : picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    picker->bucket_width = bucket_width;
    picker->bucket_width_set = 1;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_set_cooldown(picker_t *picker, uint32_t cooldown_ms)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK)
        return error;
    picker->cooldown_ms = cooldown_ms;
    picker->cooldown_set = 1;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_set_ports(picker_t *picker, const uint16_t *ports, uint32_t ports_len)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK || (ports_len != 0 && ports == NULL))
        return error != PICKER_OK ? error : picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    portlist_t copy = {0};
    if (portlist_init(&copy, ports_len) != 0)
        return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
    for (uint32_t i = 0; i < ports_len; ++i) {
        if (portlist_push(&copy, ports[i]) != 0) {
            portlist_clear(&copy);
            return picker_set_error(picker, PICKER_ERROR_OUT_OF_MEMORY);
        }
    }
    portlist_clear(&picker->ports);
    picker->ports = copy;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_add_port(picker_t *picker, uint16_t port)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK)
        return error;
    return picker_set_error(picker, portlist_push(&picker->ports, port) == 0 ?
        PICKER_OK : PICKER_ERROR_OUT_OF_MEMORY);
}

picker_error_t picker_set_flags(picker_t *picker, picker_flags_t flags)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK)
        return error;
    if (((unsigned int)flags & ~PICKER_EXCLUDE_PRIVATE_RANGES) != 0)
        return picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    picker->flags = flags;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_add_beol_cb(picker_t *picker, picker_beol_cb_t callback,
                                  void *userdata)
{
    picker_error_t error = picker_require_builder(picker);
    if (error != PICKER_OK || callback == NULL)
        return error != PICKER_OK ? error : picker_set_error(picker, PICKER_ERROR_INVALID_ARGUMENT);
    picker->beol_cb = callback;
    picker->beol_userdata = userdata;
    return picker_set_error(picker, PICKER_OK);
}

picker_error_t picker_get_error(const picker_t *picker)
{
    return picker == NULL ? PICKER_ERROR_INVALID_ARGUMENT : picker->error;
}

char *picker_error_to_string(picker_error_t error)
{
    static char *const error_strings[] = {
        "PICKER_OK",
        "PICKER_ERROR_INVALID_ARGUMENT",
        "PICKER_ERROR_INVALID_STATE",
        "PICKER_ERROR_OUT_OF_MEMORY",
        "PICKER_ERROR_INVALID_CIDR",
        "PICKER_ERROR_INVALID_RESUME_STATE",
        "PICKER_ERROR_BUFFER_TOO_SMALL",
        "PICKER_ERROR_STOPPED",
        "PICKER_ERROR_EXHAUSTED",
        "PICKER_ERROR_BEOL_CALLBACK"
    };

    if ((unsigned int)error >= sizeof(error_strings) / sizeof(error_strings[0]))
        return "PICKER_ERROR_UNKNOWN";
    return error_strings[error];
}

char *picker_config_highlight(const picker_t *picker)
{
    if (picker == NULL)
        return NULL;
    const char *cidr = picker->cidr_text == NULL ? "(unset)" : picker->cidr_text;
    const char *exclude_private = (picker->flags & PICKER_EXCLUDE_PRIVATE_RANGES) ? "true" : "false";
    int length = snprintf(NULL, 0,
        "picker_config(cidr=%s, bucket_width=%u, cooldown_ms=%u, ports=%u, exclude_private_ranges=%s)",
        cidr, (unsigned)picker->bucket_width, (unsigned)picker->cooldown_ms,
        (unsigned)picker->ports.len, exclude_private);
    if (length < 0)
        return NULL;
    char *text = malloc((size_t)length + 1);
    if (text == NULL)
        return NULL;
    snprintf(text, (size_t)length + 1,
        "picker_config(cidr=%s, bucket_width=%u, cooldown_ms=%u, ports=%u, exclude_private_ranges=%s)",
        cidr, (unsigned)picker->bucket_width, (unsigned)picker->cooldown_ms,
        (unsigned)picker->ports.len, exclude_private);
    return text;
}
