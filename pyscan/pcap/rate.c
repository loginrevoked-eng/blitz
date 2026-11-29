#include "rate.h"

int rate_throttle_init(rate_throttle_t *rt, uint32_t pps, uint32_t tick_ms)
{
    rt->pps = pps;
    if (pps == 0) {
        return 1;
    }
    uint32_t n = (uint32_t)(((uint64_t)pps * tick_ms + 500) / 1000);
    uint32_t per_pkt_ms = 1000 / pps;
    rt->pkts = 0;
    rt->ppt = n > 1 ? n : 1;
    rt->sleep_ms = tick_ms > per_pkt_ms ? tick_ms : per_pkt_ms;
    return 0;
}

void rate_throttle_wait(rate_throttle_t *rt)
{
    if (rt->pps == 0) {
        return;
    }
    if (++rt->pkts >= rt->ppt) {
        Sleep(rt->sleep_ms);
        rt->pkts = 0;
    }
}
