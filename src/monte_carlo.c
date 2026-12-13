#include "lab.h"

static uint64_t mix64(uint64_t x)
{
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

static double uniform(uint64_t counter, uint64_t seed)
{
    uint64_t bits = mix64(seed + UINT64_C(0x9e3779b97f4a7c15) * (counter + 1));
    return (double)(bits >> 11) * 0x1.0p-53;
}

void calculate_task(Task *task)
{
    uint64_t i, hits = 0;
    for (i = task->begin; i < task->end; ++i) {
        double x, y;
        x = uniform(2 * i, task->seed);
        y = uniform(2 * i + 1, task->seed);
        if (x * x + y * y <= 1.0) ++hits;
    }
    task->hits = hits;
}
