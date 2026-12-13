#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <unistd.h>

#include <zmq.h>

#include "exec.h"

typedef struct Peer
{
    unsigned char identity[255];
    size_t size;
} Peer;

typedef union WorkerRequest
{
    WorkerRoute probe;
    ExecRequest exec;
} WorkerRequest;

typedef union WorkerReply
{
    unsigned char available;
    ExecReply exec;
} WorkerReply;

typedef struct ForwardedRequest
{
    void *socket;
    Peer peer;
    WorkerReply failure;
    size_t reply_size;
    int64_t deadline_ms;
    struct ForwardedRequest *next;
} ForwardedRequest;

static volatile sig_atomic_t stopping;

static void handle_stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int send_ready(void *context, const char *endpoint, const WorkerReady *ready)
{
    void *socket = zmq_socket(context, ZMQ_PUSH);
    if (socket == NULL)
    {
        return 0;
    }

    int timeout_ms = WORKER_START_TIMEOUT_MS;
    int sent = zmq_setsockopt(socket, ZMQ_LINGER, &timeout_ms, sizeof timeout_ms) == 0 &&
               zmq_setsockopt(socket, ZMQ_SNDTIMEO, &timeout_ms, sizeof timeout_ms) == 0 &&
               zmq_connect(socket, endpoint) == 0 &&
               zmq_send(socket, ready, sizeof *ready, 0) == (int)sizeof *ready;

    zmq_close(socket);
    return sent;
}

static int receive_frame(void *socket, void *buffer, size_t capacity, int *more)
{
    *more = 0;
    int size = zmq_recv(socket, buffer, capacity, 0);
    size_t option_size = sizeof *more;
    if (size == -1 || zmq_getsockopt(socket, ZMQ_RCVMORE, more, &option_size) == -1)
    {
        return -1;
    }
    return size;
}

static int receive_request(void *socket, Peer *peer, WorkerRequest *request)
{
    int more;
    int identity_size = receive_frame(socket, peer->identity, sizeof peer->identity, &more);
    int delimiter_size = more ? receive_frame(socket, NULL, 0, &more) : -1;
    int size = more ? receive_frame(socket, request, sizeof *request, &more) : -1;
    if (more)
    {
        while (more && receive_frame(socket, NULL, 0, &more) != -1)
        {}
        return -1;
    }
    if (identity_size <= 0 || identity_size > (int)sizeof peer->identity || delimiter_size != 0)
    {
        return -1;
    }

    peer->size = (size_t)identity_size;
    return size;
}

static void send_reply(void *socket, const Peer *peer, const void *reply, size_t size)
{
    if (zmq_send(socket, peer->identity, peer->size, ZMQ_SNDMORE) != -1 &&
        zmq_send(socket, NULL, 0, ZMQ_SNDMORE) != -1)
    {
        zmq_send(socket, reply, size, 0);
    }
}

static int forward_request(void *context, ForwardedRequest **requests, ForwardedRequest *request,
                           const WorkerRoute *route, const void *message, size_t size)
{
    ForwardedRequest *pending = malloc(sizeof *pending);
    if (pending == NULL)
    {
        return 0;
    }

    *pending = *request;
    pending->socket = send_worker_request(context, route, message, size);
    if (pending->socket == NULL)
    {
        free(pending);
        return 0;
    }

    pending->next = *requests;
    *requests = pending;
    return 1;
}

static void handle_request(void *context, void *socket, ForwardedRequest **requests,
                           Timer *timer, int id, pid_t pid)
{
    WorkerRequest message;
    ForwardedRequest request = {0};
    int size = receive_request(socket, &request.peer, &message);
    int64_t now = monotonic_ms();
    WorkerRoute *route;

    if (size == (int)sizeof message.exec)
    {
        route = &message.exec.route;
        int destination = route->length > 0 && route->length <= WORKER_PATH_SIZE
                          ? route->workers[route->length - 1].id : id;
        request.failure.exec = (ExecReply){
            .request_id = message.exec.request_id,
            .node_id = destination,
            .command = message.exec.command,
            .status = EXEC_NODE_UNAVAILABLE
        };
        request.reply_size = sizeof request.failure.exec;
        request.deadline_ms = message.exec.deadline_ms;
    }
    else if (size == (int)sizeof message.probe)
    {
        route = &message.probe;
        request.reply_size = sizeof request.failure.available;
        if (route->next < route->length && route->length <= WORKER_PATH_SIZE)
        {
            request.deadline_ms = now + 1000 * (int64_t)(route->length - route->next);
        }
    }
    else
    {
        return;
    }

    if (now >= 0 && now < request.deadline_ms && !stopping &&
        route->next < route->length && route->length <= WORKER_PATH_SIZE &&
        route->workers[route->next].id == id && route->workers[route->next].pid == pid)
    {
        ++route->next;
        if (route->next == route->length)
        {
            if (size == (int)sizeof message.exec)
            {
                request.failure.exec = exec_run(timer, id, &message.exec);
            }
            else
            {
                request.failure.available = 1;
            }
        }
        else if (forward_request(context, requests, &request, route, &message, (size_t)size))
        {
            return;
        }
    }

    send_reply(socket, &request.peer, &request.failure, request.reply_size);
}

static void collect_replies(void *socket, ForwardedRequest **requests)
{
    int64_t now = monotonic_ms();
    while (*requests != NULL)
    {
        ForwardedRequest *request = *requests;
        WorkerReply reply;
        int size = zmq_recv(request->socket, &reply, request->reply_size, ZMQ_DONTWAIT);
        if (size == -1 && (errno == EAGAIN || errno == EINTR) &&
            now >= 0 && now < request->deadline_ms)
        {
            requests = &request->next;
            continue;
        }

        if (size != (int)request->reply_size)
        {
            reply = request->failure;
        }
        send_reply(socket, &request->peer, &reply, request->reply_size);
        *requests = request->next;
        zmq_close(request->socket);
        free(request);
    }
}

static int receive_commands(void *context, void *socket, int id)
{
    Timer timer = {0};
    ForwardedRequest *requests = NULL;
    pid_t pid = getpid();
    int result = EXIT_SUCCESS;
    zmq_pollitem_t listener = {.socket = socket, .events = ZMQ_POLLIN};

    while (!stopping)
    {
        int ready = zmq_poll(&listener, 1, requests == NULL ? 200 : 10);
        if (ready == -1 && errno != EINTR)
        {
            result = EXIT_FAILURE;
            break;
        }
        if (ready > 0 && (listener.revents & ZMQ_POLLIN))
        {
            handle_request(context, socket, &requests, &timer, id, pid);
        }
        collect_replies(socket, &requests);
    }

    while (requests != NULL)
    {
        ForwardedRequest *request = requests;
        requests = request->next;
        zmq_close(request->socket);
        free(request);
    }
    return result;
}

int main(int argc, char **argv)
{
    WorkerReady ready = {0};
    int parent_pid;
    if (argc != 4 || !parse_int(argv[1], &ready.id) ||
        !parse_int(argv[3], &parent_pid) || parent_pid <= 0)
    {
        fputs("Usage: worker id endpoint parent_pid\n", stderr);
        return EXIT_FAILURE;
    }

    struct sigaction action = {0};
    action.sa_handler = handle_stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGTERM, &action, NULL) == -1 ||
        prctl(PR_SET_PDEATHSIG, (long)SIGTERM, 0L, 0L, 0L) == -1 ||
        getppid() != parent_pid)
    {
        return EXIT_FAILURE;
    }

    void *context = zmq_ctx_new();
    if (context == NULL)
    {
        return EXIT_FAILURE;
    }

    int result = EXIT_FAILURE;
    void *socket = bind_worker_socket(context, ZMQ_ROUTER, 200, ready.endpoint);
    if (socket != NULL)
    {
        if (send_ready(context, argv[2], &ready))
        {
            result = receive_commands(context, socket, ready.id);
        }

        zmq_close(socket);
    }

    zmq_ctx_term(context);
    return result;
}
