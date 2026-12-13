#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <string.h>

#include <zmq.h>

#include "exec.h"

int exec_parse_command(const char *text, ExecCommand *command)
{
    if (text == NULL)
    {
        return 0;
    }
    if (strcmp(text, "start") == 0)
    {
        *command = EXEC_START;
    }
    else if (strcmp(text, "stop") == 0)
    {
        *command = EXEC_STOP;
    }
    else if (strcmp(text, "time") == 0)
    {
        *command = EXEC_TIME;
    }
    else
    {
        return 0;
    }

    return 1;
}

ExecReply exec_run(Timer *timer, int node_id, const ExecRequest *request)
{
    ExecReply reply = {
        .request_id = request->request_id,
        .node_id = node_id,
        .command = request->command,
        .status = EXEC_OK
    };

    int result;
    switch (request->command)
    {
        case EXEC_START:
            result = timer_start(timer);
            break;
        case EXEC_STOP:
            result = timer_stop(timer);
            break;
        case EXEC_TIME:
            result = timer_read(timer, &reply.milliseconds);
            break;
        default:
            reply.status = EXEC_INVALID_COMMAND;
            return reply;
    }

    if (result != 0)
    {
        reply.status = EXEC_TIMER_ERROR;
    }
    return reply;
}

void *exec_send(void *context, const ExecRequest *request)
{
    return send_worker_request(context, &request->route, request, sizeof *request);
}

int exec_receive(void *socket, ExecReply *reply)
{
    int size = zmq_recv(socket, reply, sizeof *reply, ZMQ_DONTWAIT);
    if (size == -1 && (errno == EAGAIN || errno == EINTR))
    {
        return 0;
    }

    return size == (int)sizeof *reply ? 1 : -1;
}
