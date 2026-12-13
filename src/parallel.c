#include "lab.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static void report_error(const char *operation, int32_t code)
{
    fprintf(stderr, "ERROR: %s: %s (code=%" PRId32 ")\n", operation, strerror(code), code);
}

static void cancel_tasks(Shared *shared)
{
    atomic_store_explicit(&shared->cancel, 1, memory_order_relaxed);
}

static int32_t cancelled(const Shared *shared)
{
    return atomic_load_explicit(&shared->cancel, memory_order_relaxed);
}

static int32_t lock_output(Shared *shared)
{
    int32_t code = pthread_mutex_lock(&shared->output);
    if (code) {
        report_error("pthread_mutex_lock(output)", code);
        cancel_tasks(shared);
        return 0;
    }
    return 1;
}

static int32_t unlock_output(Shared *shared)
{
    int32_t code = pthread_mutex_unlock(&shared->output);
    if (code) {
        report_error("pthread_mutex_unlock(output)", code);
        _Exit(3);
    }
    return 1;
}

int32_t log_task(const Task *task, const char *phase)
{
    uint64_t tid;
    int32_t written;
    if (task->quiet) return 1;
    tid = (uint64_t)syscall(SYS_gettid);
    if (tid == UINT64_MAX) {
        report_error("gettid", errno);
        cancel_tasks(task->shared);
        return 0;
    }
    if (!lock_output(task->shared)) return 0;
    written = printf("PID=%" PRIu64 " TID=%" PRIu64 " %s range=[%" PRIu64 ",%" PRIu64 ") hits=%" PRIu64 "\n",
                     (uint64_t)getpid(), tid, phase, task->begin, task->end, task->hits);
    unlock_output(task->shared);
    if (written < 0) {
        fprintf(stderr, "ERROR: thread log write failed.\n");
        cancel_tasks(task->shared);
        return 0;
    }
    return 1;
}

static int32_t log_ready(const Task *task, uint32_t total)
{
    uint64_t tid;
    int32_t written, flushed;
    if (task->quiet) return 1;
    tid = (uint64_t)syscall(SYS_gettid);
    if (tid == UINT64_MAX) {
        report_error("gettid", errno);
        cancel_tasks(task->shared);
        return 0;
    }
    if (!lock_output(task->shared)) return 0;
    written = printf("PID=%" PRIu64 " READY total_threads=%" PRIu32 " main_TID=%" PRIu64 "\n",
                     (uint64_t)getpid(), total, tid);
    flushed = fflush(stdout);
    unlock_output(task->shared);
    if (written < 0 || flushed == EOF) {
        fprintf(stderr, "ERROR: READY log write/flush failed.\n");
        cancel_tasks(task->shared);
        return 0;
    }
    return 1;
}

static int32_t wait_for_start(Shared *shared)
{
    while (!cancelled(shared)) {
        struct timespec deadline;
        if (clock_gettime(CLOCK_REALTIME, &deadline) == -1) {
            report_error("clock_gettime(start deadline)", errno);
            cancel_tasks(shared);
            return 0;
        }
        deadline.tv_nsec += 50000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            ++deadline.tv_sec;
            deadline.tv_nsec -= 1000000000L;
        }
        if (sem_timedwait(&shared->start, &deadline) == 0)
            return !cancelled(shared);
        if (errno == EINTR || errno == ETIMEDOUT) continue;
        report_error("sem_timedwait(start)", errno);
        cancel_tasks(shared);
        return 0;
    }
    return 0;
}

static void *worker(void *argument)
{
    Task *task = argument;
    if (!log_task(task, "CREATED") || !wait_for_start(task->shared)) return NULL;
    if (!log_task(task, "START")) return NULL;
    calculate_task(task);
    log_task(task, "DONE");
    return NULL;
}

static int32_t initialize_shared(Shared *shared)
{
    int32_t code;
    atomic_init(&shared->cancel, 0);
    if (sem_init(&shared->start, 0, 0) == -1) {
        report_error("sem_init", errno);
        return 0;
    }
    code = pthread_mutex_init(&shared->output, NULL);
    if (code) {
        report_error("pthread_mutex_init", code);
        if (sem_destroy(&shared->start) == -1)
            report_error("sem_destroy", errno);
        return 0;
    }
    return 1;
}

static int32_t destroy_shared(Shared *shared)
{
    int32_t ok = 1;
    int32_t code = pthread_mutex_destroy(&shared->output);
    if (code) {
        report_error("pthread_mutex_destroy", code);
        ok = 0;
    }
    if (sem_destroy(&shared->start) == -1) {
        report_error("sem_destroy", errno);
        ok = 0;
    }
    return ok;
}

static int32_t create_and_calculate(const Options *o, uint32_t total, Task *tasks,
                                    pthread_t *threads, Shared *shared,
                                    uint32_t *created, struct timespec *start)
{
    uint32_t i;
    uint64_t begin = 0;
    int32_t code;
    if (clock_gettime(CLOCK_MONOTONIC, start) == -1) {
        report_error("clock_gettime(start)", errno);
        return 0;
    }
    for (i = 0; i < total; ++i) {
        uint64_t length = o->samples / total + (i < o->samples % total ? 1 : 0);
        tasks[i] = (Task){begin, begin + length, o->seed, 0, shared, o->quiet};
        begin += length;
        if (cancelled(shared)) return 0;
        if (i > 0) {
            code = pthread_create(&threads[*created], NULL, worker, &tasks[i]);
            if (code) {
                report_error("pthread_create", code);
                return 0;
            }
            ++*created;
        }
    }
    if (!log_ready(&tasks[0], total)) return 0;
    for (i = 0; i < *created; ++i) {
        if (sem_post(&shared->start) == -1) {
            report_error("sem_post(start)", errno);
            return 0;
        }
    }
    if (!log_task(&tasks[0], "START")) return 0;
    calculate_task(&tasks[0]);
    return log_task(&tasks[0], "DONE");
}

static void join_threads(pthread_t *threads, uint32_t created, Shared *shared)
{
    uint32_t i;
    int32_t code;
    if (cancelled(shared)) {
        for (i = 0; i < created; ++i) {
            if (sem_post(&shared->start) == -1) {
                report_error("sem_post(cancel)", errno);
                _Exit(3);
            }
        }
    }
    for (i = 0; i < created; ++i) {
        code = pthread_join(threads[i], NULL);
        if (code) {
            report_error("pthread_join", code);
            _Exit(3);
        }
    }
}

int32_t run_parallel(const Options *o, uint64_t *hits, double *seconds,
                     uint32_t *actual_threads)
{
    uint32_t total = o->threads, created = 0, i;
    Task *tasks;
    pthread_t *threads = NULL;
    Shared shared;
    struct timespec start, end;
    int32_t ok;
    if (o->samples < total) total = (uint32_t)o->samples;
    *actual_threads = total;
    *hits = 0;
    tasks = calloc(total, sizeof(*tasks));
    if (total > 1) threads = calloc(total - 1, sizeof(*threads));
    if (!tasks || (total > 1 && !threads)) {
        fprintf(stderr, "ERROR: cannot allocate thread contexts.\n");
        free(threads);
        free(tasks);
        return 0;
    }
    if (!initialize_shared(&shared)) {
        free(threads);
        free(tasks);
        return 0;
    }
    ok = create_and_calculate(o, total, tasks, threads, &shared, &created, &start);
    if (!ok) cancel_tasks(&shared);
    join_threads(threads, created, &shared);
    if (cancelled(&shared)) ok = 0;
    if (ok) {
        if (clock_gettime(CLOCK_MONOTONIC, &end) == -1) {
            report_error("clock_gettime(end)", errno);
            ok = 0;
        } else {
            for (i = 0; i < total; ++i) *hits += tasks[i].hits;
            *seconds = (double)(end.tv_sec - start.tv_sec) +
                       (double)(end.tv_nsec - start.tv_nsec) / 1e9;
        }
    }
    if (!destroy_shared(&shared)) ok = 0;
    free(threads);
    free(tasks);
    return ok;
}
