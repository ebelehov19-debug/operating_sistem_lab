#define _POSIX_C_SOURCE 200809L

#include "timer.h"

#define NS_PER_SECOND INT64_C(1000000000)
#define NS_PER_MILLISECOND INT64_C(1000000)

static int64_t difference_ns(struct timespec start, struct timespec end)
{
    int64_t seconds = (int64_t)end.tv_sec - (int64_t)start.tv_sec;
    int64_t nanoseconds = (int64_t)end.tv_nsec - (int64_t)start.tv_nsec;

    return seconds * NS_PER_SECOND + nanoseconds;
}

int timer_start(Timer *timer)
{
    if (timer->running)
    {
        return 0;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &timer->started_at) == -1)
    {
        return -1;
    }

    timer->running = 1;
    return 0;
}

int timer_stop(Timer *timer)
{
    if (!timer->running)
    {
        return 0;
    }

    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
    {
        return -1;
    }

    timer->elapsed_ns += difference_ns(timer->started_at, now);
    timer->running = 0;
    return 0;
}

int timer_read(const Timer *timer, int64_t *milliseconds)
{
    int64_t elapsed_ns = timer->elapsed_ns;

    if (timer->running)
    {
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
        {
            return -1;
        }

        elapsed_ns += difference_ns(timer->started_at, now);
    }

    *milliseconds = elapsed_ns / NS_PER_MILLISECOND;
    return 0;
}