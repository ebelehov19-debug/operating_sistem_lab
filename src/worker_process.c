#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <zmq.h>

#include "worker_process.h"

extern char **environ;

int parse_int(const char *text, int *value)
{
    if (text == NULL || *text == '\0')
    {
        return 0;
    }

    char *end;
    errno = 0;
    long number = strtol(text, &end, 10);
    if (errno != 0 || *end != '\0' || number < INT_MIN || number > INT_MAX)
    {
        return 0;
    }

    *value = (int)number;
    return 1;
}

int64_t monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
    {
        return -1;
    }

    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void *bind_worker_socket(void *context, int type, int timeout_ms,
                         char endpoint[WORKER_ENDPOINT_SIZE])
{
    void *socket = zmq_socket(context, type);
    if (socket == NULL)
    {
        return NULL;
    }

    int linger_ms = 0;
    size_t endpoint_size = WORKER_ENDPOINT_SIZE;
    if (zmq_setsockopt(socket, ZMQ_LINGER, &linger_ms, sizeof linger_ms) == -1 ||
        zmq_setsockopt(socket, ZMQ_RCVTIMEO, &timeout_ms, sizeof timeout_ms) == -1 ||
        zmq_bind(socket, "tcp://127.0.0.1:*") == -1 ||
        zmq_getsockopt(socket, ZMQ_LAST_ENDPOINT, endpoint, &endpoint_size) == -1)
    {
        zmq_close(socket);
        return NULL;
    }

    return socket;
}

static int find_worker_executable(char path[PATH_MAX])
{
    ssize_t size = readlink("/proc/self/exe", path, PATH_MAX - 1);
    if (size == -1 || size == PATH_MAX - 1)
    {
        return -1;
    }

    path[size] = '\0';
    char *name = strrchr(path, '/');
    if (name == NULL || (size_t)(name + 1 - path) + sizeof "worker" > PATH_MAX)
    {
        return -1;
    }

    memcpy(name + 1, "worker", sizeof "worker");
    return 0;
}

int stop_worker(pid_t pid)
{
    if (pid <= 0 || (kill(pid, SIGTERM) == -1 && errno != ESRCH))
    {
        return 0;
    }

    struct timespec delay = {.tv_nsec = 50000000L};
    pid_t result;
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        do
        {
            result = waitpid(pid, NULL, WNOHANG);
        } while (result == -1 && errno == EINTR);

        if (result != 0)
        {
            return result == pid;
        }
        nanosleep(&delay, NULL);
    }

    if (kill(pid, SIGKILL) == -1 && errno != ESRCH)
    {
        return 0;
    }

    do
    {
        result = waitpid(pid, NULL, 0);
    } while (result == -1 && errno == EINTR);

    return result == pid;
}

CreateStatus start_worker(void *context, int id, Worker *worker)
{
    char path[PATH_MAX];
    if (find_worker_executable(path) == -1)
    {
        return CREATE_START_ERROR;
    }

    char endpoint[WORKER_ENDPOINT_SIZE];
    void *socket = bind_worker_socket(context, ZMQ_PULL, WORKER_START_TIMEOUT_MS, endpoint);
    if (socket == NULL)
    {
        return CREATE_CHANNEL_ERROR;
    }

    char id_text[32];
    char parent_pid_text[32];
    snprintf(id_text, sizeof id_text, "%d", id);
    snprintf(parent_pid_text, sizeof parent_pid_text, "%ld", (long)getpid());

    char *args[] = {path, id_text, endpoint, parent_pid_text, NULL};
    pid_t pid;
    if (posix_spawn(&pid, path, NULL, NULL, args, environ) != 0)
    {
        zmq_close(socket);
        return CREATE_START_ERROR;
    }

    WorkerReady ready;
    int size = zmq_recv(socket, &ready, sizeof ready, 0);
    zmq_close(socket);
    if (size != (int)sizeof ready || ready.id != id || ready.endpoint[0] == '\0' ||
        memchr(ready.endpoint, '\0', sizeof ready.endpoint) == NULL)
    {
        stop_worker(pid);
        return CREATE_READY_ERROR;
    }

    worker->id = id;
    worker->pid = pid;
    memcpy(worker->endpoint, ready.endpoint, sizeof worker->endpoint);
    return CREATE_OK;
}

static const char *route_endpoint(const WorkerRoute *route)
{
    if (route->next >= route->length || route->length > WORKER_PATH_SIZE)
    {
        return NULL;
    }

    const char *endpoint = route->workers[route->next].endpoint;
    const char prefix[] = "tcp://127.0.0.1:";
    int port;
    if (memchr(endpoint, '\0', WORKER_ENDPOINT_SIZE) == NULL ||
        strncmp(endpoint, prefix, sizeof prefix - 1) != 0 ||
        !parse_int(endpoint + sizeof prefix - 1, &port) || port <= 0 || port > 65535)
    {
        return NULL;
    }

    return endpoint;
}

void *send_worker_request(void *context, const WorkerRoute *route,
                          const void *message, size_t size)
{
    const char *endpoint = route_endpoint(route);
    if (endpoint == NULL)
    {
        return NULL;
    }

    void *socket = zmq_socket(context, ZMQ_REQ);
    if (socket == NULL)
    {
        return NULL;
    }

    int linger_ms = 0;
    if (zmq_setsockopt(socket, ZMQ_LINGER, &linger_ms, sizeof linger_ms) == -1 ||
        zmq_connect(socket, endpoint) == -1 ||
        zmq_send(socket, message, size, ZMQ_DONTWAIT) != (int)size)
    {
        zmq_close(socket);
        return NULL;
    }

    return socket;
}

int probe_worker(void *context, const WorkerRoute *route)
{
    const char *endpoint = route_endpoint(route);
    if (endpoint == NULL)
    {
        return 0;
    }

    void *socket = zmq_socket(context, ZMQ_REQ);
    if (socket == NULL)
    {
        return 0;
    }

    int linger_ms = 0;
    int immediate = 1;
    int send_timeout_ms = 500;
    int recv_timeout_ms = 500 + 1000 * (int)(route->length - route->next);
    int available = 0;

    if (zmq_setsockopt(socket, ZMQ_LINGER, &linger_ms, sizeof linger_ms) == 0 &&
        zmq_setsockopt(socket, ZMQ_IMMEDIATE, &immediate, sizeof immediate) == 0 &&
        zmq_setsockopt(socket, ZMQ_SNDTIMEO, &send_timeout_ms, sizeof send_timeout_ms) == 0 &&
        zmq_setsockopt(socket, ZMQ_RCVTIMEO, &recv_timeout_ms, sizeof recv_timeout_ms) == 0 &&
        zmq_connect(socket, endpoint) == 0 &&
        zmq_send(socket, route, sizeof *route, 0) == (int)sizeof *route)
    {
        unsigned char reply;
        available = zmq_recv(socket, &reply, sizeof reply, 0) == (int)sizeof reply && reply == 1;
    }

    zmq_close(socket);
    return available;
}
