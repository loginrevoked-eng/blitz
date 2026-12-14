#include "task.h"
#include <time.h>

uint64_t task_now_ms(void) {
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    }
    time_t now = time(NULL);
    return (now < 0) ? 0 : (uint64_t)now * 1000ULL;
}
