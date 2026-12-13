#ifndef WORKER_PROCESS_H
#define WORKER_PROCESS_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define WORKER_ENDPOINT_SIZE 64
#define WORKER_PATH_SIZE (sizeof(size_t) * CHAR_BIT + 1)
#define WORKER_START_TIMEOUT_MS 2000

typedef struct Worker
{
    int id;
    pid_t pid;
    char endpoint[WORKER_ENDPOINT_SIZE];
} Worker;

typedef struct WorkerReady
{
    int id;
    char endpoint[WORKER_ENDPOINT_SIZE];
} WorkerReady;

typedef enum CreateStatus
{
    CREATE_OK,
    CREATE_CHANNEL_ERROR,
    CREATE_START_ERROR,
    CREATE_READY_ERROR
} CreateStatus;

typedef struct WorkerRoute
{
    size_t next;
    size_t length;
    Worker workers[WORKER_PATH_SIZE];
} WorkerRoute;

int parse_int(const char *text, int *value);
int64_t monotonic_ms(void);
void *bind_worker_socket(void *context, int type, int timeout_ms,
                         char endpoint[WORKER_ENDPOINT_SIZE]);
CreateStatus start_worker(void *context, int id, Worker *worker);
int stop_worker(pid_t pid);
int probe_worker(void *context, const WorkerRoute *route);
void *send_worker_request(void *context, const WorkerRoute *route,
                          const void *message, size_t size);

#endif
