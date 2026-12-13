#ifndef EXEC_H
#define EXEC_H

#include <stdint.h>

#include "timer.h"
#include "worker_process.h"

typedef enum ExecCommand
{
    EXEC_START,
    EXEC_STOP,
    EXEC_TIME
} ExecCommand;

typedef enum ExecStatus
{
    EXEC_OK,
    EXEC_NODE_UNAVAILABLE,
    EXEC_TIMER_ERROR,
    EXEC_INVALID_COMMAND
} ExecStatus;

typedef struct ExecRequest
{
    uint64_t request_id;
    int64_t deadline_ms;
    WorkerRoute route;
    ExecCommand command;
} ExecRequest;

typedef struct ExecReply
{
    uint64_t request_id;
    int node_id;
    ExecCommand command;
    ExecStatus status;
    int64_t milliseconds;
} ExecReply;

int exec_parse_command(const char *text, ExecCommand *command);
ExecReply exec_run(Timer *timer, int node_id, const ExecRequest *request);

void *exec_send(void *context, const ExecRequest *request);
int exec_receive(void *socket, ExecReply *reply);

#endif
