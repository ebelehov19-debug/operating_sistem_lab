#ifndef LAB_H
#define LAB_H
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdint.h>

typedef struct {
    double radius;
    uint64_t samples;
    uint64_t seed;
    uint32_t threads;
    int32_t quiet;
} Options;

typedef struct {
    sem_t start;
    pthread_mutex_t output;
    _Atomic(int32_t) cancel;
} Shared;

typedef struct {
    uint64_t begin, end, seed, hits;
    Shared *shared;
    int32_t quiet;
} Task;

int32_t parse_options(int32_t argc, char **argv, Options *options);
void print_usage(const char *program);
void calculate_task(Task *task);
int32_t run_parallel(const Options *options, uint64_t *hits, double *seconds,
                     uint32_t *actual_threads);
int32_t log_task(const Task *task, const char *phase);
#endif
