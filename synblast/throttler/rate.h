#ifndef RATE_THROTTLE_H
#define RATE_THROTTLE_H

#include <stdint.h>
#include <stdatomic.h>
#include <windows.h>

typedef struct {
    uint32_t pps;
    uint32_t pkts;
    uint32_t ppt;
    DWORD    sleep_ms;
    uint64_t tx;
    uint64_t last_tx;
    uint64_t last_call;
    atomic_uint_fast64_t effective_pps;
} rate_throttle_t;

int rate_throttle_init(rate_throttle_t *rt, uint32_t pps, uint32_t tick_ms);
void rate_throttle_wait(rate_throttle_t *rt, HANDLE tx_stop, uint64_t tx);
uint64_t rate_throttle_get_epps(const rate_throttle_t *rt);

#endif
