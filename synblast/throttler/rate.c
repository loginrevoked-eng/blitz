#include "rate.h"
#include <synchapi.h>

int rate_throttle_init(rate_throttle_t *rt, uint32_t pps, uint32_t tick_ms)
{
    rt->pkts = 0;
    rt->ppt = 1;
    rt->sleep_ms = 0;
    rt->tx = 0;
    rt->last_tx = 0;
    rt->last_call = 0;
    atomic_init(&rt->effective_pps, 0);
    rt->pps = pps;
    if (pps == 0)
        return 1;

    if (tick_ms == 0)
        return 0;

    uint32_t n = (uint32_t)(((uint64_t)pps * tick_ms + 500) / 1000);
    uint32_t per_pkt_ms = 1000 / pps;
    rt->ppt = n > 1 ? n : 1;
    rt->sleep_ms = tick_ms > per_pkt_ms ? tick_ms : per_pkt_ms;
    return 0;
}

void rate_throttle_wait(rate_throttle_t *rt, HANDLE tx_stop, uint64_t tx)
{
    rt->tx = tx;
    if (rt->pps == 0 || rt->sleep_ms == 0)
    {
        return;
    }
    if (++rt->pkts >= rt->ppt)
    {
        if(tx_stop)
        {
            WaitForSingleObject(tx_stop, rt->sleep_ms);
        }
        else
        {
            Sleep(rt->sleep_ms);
        }
        rt->pkts = 0;
    }
}

uint64_t rate_throttle_get_epps(const rate_throttle_t *rt)
{
    return rt == NULL ? 0 :
        (uint64_t)atomic_load_explicit(&rt->effective_pps, memory_order_relaxed);
}
