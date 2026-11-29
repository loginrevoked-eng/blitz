#ifndef POOL_INIT_H
#define POOL_INIT_H

#include "picker.h"
#include "hook.h"

IpPicker *IpPicker_Initialize(char *cidr_text, uint32_t bucket_width,
                              uint32_t cooldown_period,
                              const uint16_t *ports, uint32_t ports_len,
                              const char *resume_json, IpPickerFlags flags,
                              InitCallback callback, void *callback_arg);

IpPicker *IpPicker_InitSimple(char *cidr, uint32_t max_hosts, uint32_t rate,
                              const uint16_t *ports, uint32_t ports_len,
                              IpPickerFlags flags);

char *IpPicker_ConfigHighlight(IpPicker *picker);
#endif
