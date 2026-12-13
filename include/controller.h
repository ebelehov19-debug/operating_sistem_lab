#ifndef CONTROLLER_H
#define CONTROLLER_H

#include <stddef.h>
#include <stdint.h>

#include "exec.h"
#include "worker_process.h"

typedef struct ExecTask
{
    uint64_t request_id;
    ExecCommand command;
    struct ExecTask *next;
} ExecTask;

typedef struct Node
{
    Worker worker;
    struct Node *left;
    struct Node *right;
    struct Node *next_failed;
    ExecTask *first_exec;
    ExecTask *last_exec;
    void *exec_socket;
    int64_t exec_deadline_ms;
} Node;

typedef struct PingCheck
{
    int id;
    void *socket;
    int64_t deadline_ms;
    int available;
} PingCheck;

typedef struct PingBatch
{
    size_t count;
    PingCheck checks[];
} PingBatch;

typedef struct Controller
{
    void *context;
    Node *root;
    Node *failed_nodes;
    uint64_t next_request_id;
    PingBatch *ping_batch;
    size_t queued_pings;
    int interactive;
} Controller;

typedef struct InputLine
{
    char *data;
    size_t length;
    size_t capacity;
} InputLine;

#endif
