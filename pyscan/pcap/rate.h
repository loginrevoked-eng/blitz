#ifndef RATE_THROTTLE_H
#define RATE_THROTTLE_H

#include <stdint.h>
#include <windows.h>

typedef struct {
    uint32_t pps;
    uint32_t pkts;
    uint32_t ppt;
    DWORD    sleep_ms;
} rate_throttle_t;

int rate_throttle_init(rate_throttle_t *rt, uint32_t pps, uint32_t tick_ms);
void rate_throttle_wait(rate_throttle_t *rt);

#endif
