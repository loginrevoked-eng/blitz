#include "time.h"
#include <time.h>
uint64_t time_now_ns(void) { struct timespec ts; if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0; return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec; }
uint32_t time_remaining_ms(uint64_t expires_at, uint64_t now) { if (expires_at <= now) return 0; uint64_t ms=(expires_at-now+999999ULL)/1000000ULL; return ms >= UINT32_MAX ? UINT32_MAX-1 : (uint32_t)ms; }
