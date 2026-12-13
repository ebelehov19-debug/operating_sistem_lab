#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>
#include <time.h>

typedef struct Timer
{
    struct timespec started_at;
    int64_t elapsed_ns;
    int running;
} Timer;

int timer_start(Timer *timer);
int timer_stop(Timer *timer);
int timer_read(const Timer *timer, int64_t *milliseconds);

#endif
