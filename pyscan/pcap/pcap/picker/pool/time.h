#ifndef POOL_TIME_H
#define POOL_TIME_H

#include <windows.h>
#include <stdint.h>

uint64_t time_now_ns(void);
DWORD time_remaining_ms(uint64_t expires_at, uint64_t now);

#endif
