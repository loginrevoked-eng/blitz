#include "rate.h"
#include <synchapi.h>
#include <sysinfoapi.h>

void rate_throttle_calculate_epps(rate_throttle_t *rate)
{
    if (!rate)
        return;

    AcquireSRWLockExclusive(&rate->epps_lock);
    uint64_t now = GetTickCount64();
    if (rate->last_call == 0) {
        rate->last_call = now;
        rate->last_tx = rate->tx;
        ReleaseSRWLockExclusive(&rate->epps_lock);
        return;
    }

    uint64_t elapsed_ms = now - rate->last_call;
    if (elapsed_ms == 0) {
        ReleaseSRWLockExclusive(&rate->epps_lock);
        return;
    }

    uint64_t epps = (rate->tx - rate->last_tx) * 1000u / elapsed_ms;
    atomic_store_explicit(&rate->effective_pps, epps, memory_order_relaxed);
    if (elapsed_ms >= 1000) {
        rate->last_call = now;
        rate->last_tx = rate->tx;
    }
    ReleaseSRWLockExclusive(&rate->epps_lock);
}

int rate_throttle_init(rate_throttle_t *rt, uint32_t pps, uint32_t tick_ms)
{
    rt->pkts = 0;
    rt->ppt = 1;
    rt->sleep_ms = 0;
    rt->tx = 0;
    rt->last_tx = 0;
    rt->last_call = 0;
    atomic_init(&rt->effective_pps, 0);
    InitializeSRWLock(&rt->epps_lock);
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
    AcquireSRWLockExclusive(&rt->epps_lock);
    rt->tx = tx;
    ReleaseSRWLockExclusive(&rt->epps_lock);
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
