#ifndef PICKER_H
#define PICKER_H

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include "cidr.h"
#include "bucket.h"

typedef enum {
    IP_PICKER_NONE = 0,
    IP_PICKER_RESUMABLE = 1 << 0,
    IP_PICKER_EXCLUDE_PRIVATE_RANGES = 1 << 1
} IpPickerFlags;

typedef struct {
    char *cidr_text;
    uint32_t bucket_width;
    uint32_t cooldown_period;
    int exclude_private_ranges;
} IpPickerConfig;

typedef struct {
    SRWLOCK lock;
    CONDITION_VARIABLE eligible_nonempty;
    CONDITION_VARIABLE cooldown_nonempty;
    int stop;
} IpPickerThreading;

typedef struct {
    CidrRange *universe;
    IpPickerConfig config;
    IpPickerFlags flags;
    BucketList *eligible;
    BucketList *cooldown;
    IpPickerThreading threading;
    HANDLE coowldown_worker;

    const uint16_t *ports;
    uint32_t ports_len;
} IpPicker;

DWORD WINAPI IpPicker_CooldownWorker(LPVOID picker_void);
void IpPicker_SetPorts(IpPicker *picker, const uint16_t *ports, uint32_t ports_len);
int IpPicker_Pick(IpPicker *picker, Ipv4 *out, uint64_t *picked_index);
int IpPicker_PickPair(IpPicker *picker, Ipv4 *out_ip, uint16_t *out_port, uint64_t *picked_index);
uint64_t IpPicker_InitialExhaustionCount(const IpPicker *picker);
unsigned int IpPicker_GetLength(void);
void IpPicker_Stop(IpPicker *picker);
void IpPicker_RequestStop(IpPicker *picker);
int InitEligibleList(IpPicker *picker);
void IpPicker_Finalize(IpPicker *picker);

#endif /* PICKER_H */
