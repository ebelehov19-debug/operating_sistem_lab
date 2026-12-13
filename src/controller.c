#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zmq.h>

#include "controller.h"

static size_t subtree_size(const Node *node)
{
    if (node == NULL)
    {
        return 0;
    }

    return 1 + subtree_size(node->left) + subtree_size(node->right);
}

static void append_worker(WorkerRoute *route, const Worker *worker)
{
    route->workers[route->length++] = *worker;
}

static Node **find_slot(Node **root, WorkerRoute *route)
{
    Node **slot = root;

    while (*slot != NULL)
    {
        Node *node = *slot;
        append_worker(route, &node->worker);

        if (subtree_size(node->left) <= subtree_size(node->right))
        {
            slot = &node->left;
        }
        else
        {
            slot = &node->right;
        }
    }

    return slot;
}

static Node **find_node(Node **slot, int id, WorkerRoute *route)
{
    Node *node = *slot;
    if (node == NULL)
    {
        return NULL;
    }

    append_worker(route, &node->worker);
    if (node->worker.id == id)
    {
        return slot;
    }

    Node **found = find_node(&node->left, id, route);
    if (found == NULL)
    {
        found = find_node(&node->right, id, route);
    }
    if (found == NULL)
    {
        --route->length;
    }
    return found;
}

static Node **find_last_leaf(Node **slot)
{
    while ((*slot)->left != NULL || (*slot)->right != NULL)
    {
        Node *node = *slot;
        if (subtree_size(node->left) > subtree_size(node->right))
        {
            slot = &node->left;
        }
        else
        {
            slot = &node->right;
        }
    }
    return slot;
}

static Node *detach_node(Node **slot, Node **last_slot)
{
    Node *node = *slot;
    Node *last = *last_slot;
    *last_slot = NULL;
    if (node != last)
    {
        last->left = node->left;
        last->right = node->right;
        *slot = last;
    }

    node->left = NULL;
    node->right = NULL;
    return node;
}

static Node **find_node_by_pid(Node **slot, pid_t pid)
{
    Node *node = *slot;
    if (node == NULL)
    {
        return NULL;
    }
    if (node->worker.pid == pid)
    {
        return slot;
    }

    Node **found = find_node_by_pid(&node->left, pid);
    return found != NULL ? found : find_node_by_pid(&node->right, pid);
}

static Node **find_failed_slot(Controller *controller, int id)
{
    Node **slot = &controller->failed_nodes;
    while (*slot != NULL && (*slot)->worker.id != id)
    {
        slot = &(*slot)->next_failed;
    }
    return slot;
}

static int probe_leaf(void *context, const Node *node)
{
    WorkerRoute route = {0};
    append_worker(&route, &node->worker);
    return probe_worker(context, &route);
}

static Node *find_available_leaf(void *context, Node *node, const Node *skip)
{
    if (node == NULL || node == skip)
    {
        return NULL;
    }
    if (node->left == NULL && node->right == NULL)
    {
        return probe_leaf(context, node) ? node : NULL;
    }

    Node *leaf = find_available_leaf(context, node->left, skip);
    return leaf != NULL ? leaf : find_available_leaf(context, node->right, skip);
}

static void free_tree(Node *node)
{
    if (node != NULL)
    {
        free_tree(node->left);
        free_tree(node->right);
        stop_worker(node->worker.pid);
        free(node);
    }
}

static const char *create_error(CreateStatus status)
{
    switch (status)
    {
        case CREATE_CHANNEL_ERROR:
            return "Error: Cannot open worker channel";
        case CREATE_START_ERROR:
            return "Error: Cannot start worker";
        case CREATE_READY_ERROR:
            return "Error: Worker did not confirm startup";
        default:
            return "Error: Invalid create response";
    }
}

static void create_node(Controller *controller, int id)
{
    WorkerRoute route = {0};
    if (find_node(&controller->root, id, &route) != NULL)
    {
        puts("Error: Already exists");
        return;
    }

    Node **slot = find_slot(&controller->root, &route);
    if (route.length != 0 && !probe_worker(controller->context, &route))
    {
        puts("Error: Parent is unavailable");
        return;
    }

    Node *node = calloc(1, sizeof *node);
    if (node == NULL)
    {
        puts("Error: Cannot allocate node");
        return;
    }

    CreateStatus status = start_worker(controller->context, id, &node->worker);
    if (status != CREATE_OK)
    {
        puts(create_error(status));
        free(node);
        return;
    }

    *slot = node;
    Node **failed_slot = find_failed_slot(controller, id);
    if (*failed_slot != NULL)
    {
        Node *failed = *failed_slot;
        *failed_slot = failed->next_failed;
        free(failed);
    }
    printf("Ok: %ld\n", (long)node->worker.pid);
}

static void remove_node(Controller *controller, int id)
{
    WorkerRoute route = {0};
    void *context = controller->context;
    Node **slot = find_node(&controller->root, id, &route);
    if (slot == NULL)
    {
        puts(*find_failed_slot(controller, id) == NULL ? "Error: Not found" :
             "Error: Node is unavailable");
        return;
    }
    if (!probe_worker(context, &route))
    {
        puts("Error: Node is unavailable");
        return;
    }

    Node *node = *slot;
    Node **last_slot = find_last_leaf(&controller->root);
    Node *last = *last_slot;
    Node *replacement = last;
    if ((node->left != NULL || node->right != NULL) && !probe_leaf(context, last))
    {
        replacement = find_available_leaf(context, controller->root, last);
        if (replacement == NULL)
        {
            puts("Error: No available replacement leaf");
            return;
        }
    }

    if (!stop_worker(node->worker.pid))
    {
        puts("Error: Cannot stop worker");
        return;
    }

    if (replacement != last)
    {
        Worker worker = replacement->worker;
        replacement->worker = last->worker;
        last->worker = worker;
    }

    free(detach_node(slot, last_slot));
    puts("Ok");
}

static void print_prompt(const Controller *controller)
{
    if (controller->interactive)
    {
        fputs("> ", stdout);
    }
    fflush(stdout);
}

static void print_exec_reply(const Controller *controller, const ExecReply *reply)
{
    if (controller->interactive)
    {
        putchar('\n');
    }

    switch (reply->status)
    {
        case EXEC_OK:
            if (reply->command == EXEC_TIME)
            {
                printf("Ok: %d: %" PRId64 "\n", reply->node_id, reply->milliseconds);
            }
            else
            {
                printf("Ok: %d\n", reply->node_id);
            }
            break;
        case EXEC_TIMER_ERROR:
            printf("Error: %d: Timer failed\n", reply->node_id);
            break;
        case EXEC_INVALID_COMMAND:
            printf("Error: %d: Invalid command\n", reply->node_id);
            break;
        default:
            printf("Error: %d: Node is unavailable\n", reply->node_id);
            break;
    }

    print_prompt(controller);
}

static void queue_exec(Controller *controller, int id, ExecCommand command)
{
    WorkerRoute route = {0};
    Node **slot = find_node(&controller->root, id, &route);
    if (slot == NULL)
    {
        const char *reason = *find_failed_slot(controller, id) == NULL ?
                             "Not found" : "Node is unavailable";
        printf("Error: %d: %s\n", id, reason);
        return;
    }

    ExecTask *task = calloc(1, sizeof *task);
    if (task == NULL)
    {
        printf("Error: %d: Cannot allocate request\n", id);
        return;
    }

    task->request_id = ++controller->next_request_id;
    task->command = command;
    Node *node = *slot;
    if (node->last_exec == NULL)
    {
        node->first_exec = task;
    }
    else
    {
        node->last_exec->next = task;
    }
    node->last_exec = task;
}

static void process_node_exec(const Controller *controller, Node *node, const WorkerRoute *route)
{
    ExecTask *task = node->first_exec;
    if (task == NULL)
    {
        return;
    }

    int64_t now = monotonic_ms();
    if (node->exec_socket == NULL && now >= 0)
    {
        node->exec_deadline_ms = now + 1000 + 500 * (int64_t)route->length;
        ExecRequest request = {
            .request_id = task->request_id,
            .deadline_ms = node->exec_deadline_ms,
            .route = *route,
            .command = task->command
        };
        node->exec_socket = exec_send(controller->context, &request);
    }

    ExecReply reply;
    int received = node->exec_socket == NULL ? -1 : exec_receive(node->exec_socket, &reply);
    if (received == 0 && now >= 0 && now < node->exec_deadline_ms)
    {
        return;
    }
    if (received != 1 || reply.request_id != task->request_id ||
        reply.node_id != node->worker.id || reply.command != task->command)
    {
        reply = (ExecReply){
            .node_id = node->worker.id,
            .command = task->command,
            .status = EXEC_NODE_UNAVAILABLE
        };
    }

    if (node->exec_socket != NULL)
    {
        zmq_close(node->exec_socket);
        node->exec_socket = NULL;
    }
    node->first_exec = task->next;
    if (node->first_exec == NULL)
    {
        node->last_exec = NULL;
    }
    free(task);
    print_exec_reply(controller, &reply);
}

static int poll_exec_tree(const Controller *controller, Node *node, WorkerRoute *route)
{
    if (node == NULL)
    {
        return 0;
    }

    append_worker(route, &node->worker);
    process_node_exec(controller, node, route);
    int left_pending = poll_exec_tree(controller, node->left, route);
    int right_pending = poll_exec_tree(controller, node->right, route);
    --route->length;
    return node->first_exec != NULL || left_pending || right_pending;
}

static int poll_exec(const Controller *controller)
{
    WorkerRoute route = {0};
    return poll_exec_tree(controller, controller->root, &route);
}

static int send_ping_checks(void *context, const Node *node, WorkerRoute *route,
                            PingCheck **next, int64_t started_ms)
{
    if (node == NULL)
    {
        return 1;
    }

    append_worker(route, &node->worker);
    PingCheck *check = (*next)++;
    check->id = node->worker.id;
    check->deadline_ms = started_ms + 500 + 1000 * (int64_t)route->length;
    check->socket = send_worker_request(context, route, route, sizeof *route);
    int sent = check->socket != NULL &&
               send_ping_checks(context, node->left, route, next, started_ms) &&
               send_ping_checks(context, node->right, route, next, started_ms);
    --route->length;
    return sent;
}

static void free_ping_batch(PingBatch *batch)
{
    for (size_t i = 0; i < batch->count; ++i)
    {
        if (batch->checks[i].socket != NULL)
        {
            zmq_close(batch->checks[i].socket);
        }
    }
    free(batch);
}

static void reap_workers(Controller *controller)
{
    int tree_changed = 0;
    while (1)
    {
        int status;
        pid_t pid = waitpid(-1, &status, WNOHANG);
        if (pid == -1 && errno == EINTR)
        {
            continue;
        }
        if (pid <= 0)
        {
            break;
        }
        if (!WIFEXITED(status) && !WIFSIGNALED(status))
        {
            continue;
        }

        Node **slot = find_node_by_pid(&controller->root, pid);
        if (slot == NULL)
        {
            continue;
        }

        Node *node = detach_node(slot, find_last_leaf(&controller->root));
        if (node->exec_socket != NULL)
        {
            zmq_close(node->exec_socket);
            node->exec_socket = NULL;
        }
        while (node->first_exec != NULL)
        {
            ExecTask *task = node->first_exec;
            node->first_exec = task->next;
            ExecReply reply = {.node_id = node->worker.id, .status = EXEC_NODE_UNAVAILABLE};
            print_exec_reply(controller, &reply);
            free(task);
        }
        node->last_exec = NULL;
        node->worker.pid = 0;
        node->next_failed = controller->failed_nodes;
        controller->failed_nodes = node;
        tree_changed = 1;
    }

    if (tree_changed && controller->ping_batch != NULL)
    {
        free_ping_batch(controller->ping_batch);
        controller->ping_batch = NULL;
        ++controller->queued_pings;
    }
}

static PingBatch *start_pingall(const Controller *controller)
{
    size_t count = subtree_size(controller->root);
    for (const Node *node = controller->failed_nodes; node != NULL; node = node->next_failed)
    {
        ++count;
    }

    int64_t now = monotonic_ms();
    if (now < 0 || count > (SIZE_MAX - sizeof(PingBatch)) / sizeof(PingCheck))
    {
        return NULL;
    }

    PingBatch *batch = calloc(1, sizeof *batch + count * sizeof batch->checks[0]);
    if (batch == NULL)
    {
        return NULL;
    }

    batch->count = count;
    WorkerRoute route = {0};
    PingCheck *next = batch->checks;
    if (!send_ping_checks(controller->context, controller->root, &route, &next, now))
    {
        free_ping_batch(batch);
        return NULL;
    }
    for (const Node *node = controller->failed_nodes; node != NULL; node = node->next_failed)
    {
        next->id = node->worker.id;
        ++next;
    }

    return batch;
}

static int compare_ping_ids(const void *left, const void *right)
{
    int left_id = ((const PingCheck *)left)->id;
    int right_id = ((const PingCheck *)right)->id;
    return (left_id > right_id) - (left_id < right_id);
}

static void print_pingall(PingBatch *batch)
{
    if (batch->count > 1)
    {
        qsort(batch->checks, batch->count, sizeof batch->checks[0], compare_ping_ids);
    }

    fputs("Ok: ", stdout);
    int first = 1;
    for (size_t i = 0; i < batch->count; ++i)
    {
        if (!batch->checks[i].available)
        {
            printf("%s%d", first ? "" : ";", batch->checks[i].id);
            first = 0;
        }
    }
    if (first)
    {
        fputs("-1", stdout);
    }
    putchar('\n');
}

static int poll_ping_checks(PingBatch *batch)
{
    int pending = 0;
    int64_t now = monotonic_ms();
    for (size_t i = 0; i < batch->count; ++i)
    {
        PingCheck *check = &batch->checks[i];
        if (check->socket == NULL)
        {
            continue;
        }

        unsigned char available;
        int size = zmq_recv(check->socket, &available, sizeof available, ZMQ_DONTWAIT);
        if (size == -1 && (errno == EAGAIN || errno == EINTR) &&
            now >= 0 && now < check->deadline_ms)
        {
            pending = 1;
            continue;
        }

        check->available = size == (int)sizeof available && available == 1;
        zmq_close(check->socket);
        check->socket = NULL;
    }
    return pending;
}

static int poll_pingall(Controller *controller)
{
    if (controller->ping_batch == NULL && controller->queued_pings != 0)
    {
        --controller->queued_pings;
        controller->ping_batch = start_pingall(controller);
        if (controller->ping_batch == NULL)
        {
            puts("Error: Cannot start availability check");
            print_prompt(controller);
        }
    }

    if (controller->ping_batch != NULL && !poll_ping_checks(controller->ping_batch))
    {
        if (controller->interactive)
        {
            putchar('\n');
        }
        print_pingall(controller->ping_batch);
        free_ping_batch(controller->ping_batch);
        controller->ping_batch = NULL;
        print_prompt(controller);
    }

    return controller->ping_batch != NULL || controller->queued_pings != 0;
}

static int poll_requests(Controller *controller)
{
    reap_workers(controller);
    int exec_pending = poll_exec(controller);
    int ping_pending = poll_pingall(controller);
    return exec_pending || ping_pending;
}

static void drain_requests(Controller *controller)
{
    while (poll_requests(controller))
    {
        poll(NULL, 0, 10);
    }
}

static int execute_line(Controller *controller, char *line)
{
    reap_workers(controller);
    const char *spaces = " \t\r\n";
    char *command = strtok(line, spaces);
    if (command == NULL)
    {
        print_prompt(controller);
        return 1;
    }
    if (strcmp(command, "exit") == 0)
    {
        return 0;
    }

    int id;
    if (strcmp(command, "exec") == 0)
    {
        ExecCommand action;
        if (!parse_int(strtok(NULL, spaces), &id) ||
            !exec_parse_command(strtok(NULL, spaces), &action) ||
            strtok(NULL, spaces) != NULL)
        {
            puts("Error: Usage: exec id start|stop|time");
        }
        else
        {
            queue_exec(controller, id, action);
        }
    }
    else if (strcmp(command, "pingall") == 0)
    {
        if (strtok(NULL, spaces) != NULL)
        {
            puts("Error: Usage: pingall");
        }
        else
        {
            ++controller->queued_pings;
        }
    }
    else if (strcmp(command, "remove") == 0)
    {
        if (!parse_int(strtok(NULL, spaces), &id) || strtok(NULL, spaces) != NULL)
        {
            puts("Error: Usage: remove id");
        }
        else
        {
            drain_requests(controller);
            remove_node(controller, id);
        }
    }
    else if (strcmp(command, "create") == 0)
    {
        char *id_text = strtok(NULL, spaces);
        char *parent_text = strtok(NULL, spaces);
        int parent;
        if (!parse_int(id_text, &id) ||
            (parent_text != NULL && !parse_int(parent_text, &parent)) ||
            strtok(NULL, spaces) != NULL)
        {
            puts("Error: Usage: create id [parent]");
        }
        else
        {
            drain_requests(controller);
            create_node(controller, id);
        }
    }
    else
    {
        puts("Error: Unknown command");
    }

    print_prompt(controller);
    return 1;
}

static int read_commands(Controller *controller, InputLine *line)
{
    char input[4096];
    ssize_t size = read(STDIN_FILENO, input, sizeof input);
    if (size == 0)
    {
        if (line->length != 0)
        {
            line->data[line->length] = '\0';
            execute_line(controller, line->data);
        }
        return 0;
    }

    for (ssize_t i = 0; i < size; ++i)
    {
        if (input[i] == '\n')
        {
            line->data[line->length] = '\0';
            if (!execute_line(controller, line->data))
            {
                return 0;
            }
            line->length = 0;
        }
        else
        {
            if (line->length == line->capacity - 1)
            {
                if (line->capacity > SIZE_MAX / 2)
                {
                    errno = ENOMEM;
                    return -1;
                }
                size_t capacity = line->capacity * 2;
                char *data = realloc(line->data, capacity);
                if (data == NULL)
                {
                    return -1;
                }
                line->data = data;
                line->capacity = capacity;
            }
            line->data[line->length++] = input[i];
        }
    }

    return 1;
}

static int open_child_events(void)
{
    sigset_t mask;
    struct sigaction action = {.sa_handler = SIG_DFL, .sa_flags = SA_NOCLDSTOP};
    if (sigemptyset(&mask) == -1 || sigaddset(&mask, SIGCHLD) == -1 ||
        sigprocmask(SIG_BLOCK, &mask, NULL) == -1 || sigemptyset(&action.sa_mask) == -1 ||
        sigaction(SIGCHLD, &action, NULL) == -1)
    {
        return -1;
    }

    return signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
}

static int read_child_event(int fd)
{
    struct signalfd_siginfo event;
    ssize_t size;
    do
    {
        size = read(fd, &event, sizeof event);
    } while (size == -1 && errno == EINTR);

    return size == (ssize_t)sizeof event || (size == -1 && errno == EAGAIN);
}

int main(void)
{
    int child_events = open_child_events();
    if (child_events == -1)
    {
        perror("Error: Cannot monitor worker processes");
        return EXIT_FAILURE;
    }

    Controller controller = 
    {
        .context = zmq_ctx_new(),
        .interactive = isatty(STDIN_FILENO)
    };
    if (controller.context == NULL)
    {
        fputs("Error: Cannot initialize ZeroMQ\n", stderr);
        close(child_events);
        return EXIT_FAILURE;
    }

    InputLine line = {.capacity = 128};
    line.data = malloc(line.capacity);
    if (line.data == NULL)
    {
        zmq_ctx_term(controller.context);
        close(child_events);
        return EXIT_FAILURE;
    }

    print_prompt(&controller);
    struct pollfd events[] = {
        {.fd = STDIN_FILENO, .events = POLLIN},
        {.fd = child_events, .events = POLLIN}
    };
    int result = EXIT_SUCCESS;
    while(1)
    {
        int pending = poll_requests(&controller);
        int ready = poll(events, sizeof events / sizeof events[0], pending ? 10 : -1);
        if (ready == -1 && errno == EINTR)
        {
            continue;
        }
        if (ready == -1 || (events[0].revents & (POLLERR | POLLNVAL)))
        {
            fputs("Error: Cannot read commands\n", stderr);
            result = EXIT_FAILURE;
            break;
        }
        if (events[1].revents & (POLLERR | POLLHUP | POLLNVAL) ||
            ((events[1].revents & POLLIN) && !read_child_event(child_events)))
        {
            fputs("Error: Cannot monitor worker processes\n", stderr);
            result = EXIT_FAILURE;
            break;
        }
        if (events[1].revents & POLLIN)
        {
            reap_workers(&controller);
        }
        if (ready > 0 && (events[0].revents & (POLLIN | POLLHUP)))
        {
            int read_result = read_commands(&controller, &line);
            if (read_result <= 0)
            {
                if (read_result == -1)
                {
                    fputs("Error: Cannot read commands\n", stderr);
                    result = EXIT_FAILURE;
                }
                break;
            }
        }
    }

    controller.interactive = 0;
    drain_requests(&controller);
    free_tree(controller.root);
    while (controller.failed_nodes != NULL)
    {
        Node *node = controller.failed_nodes;
        controller.failed_nodes = node->next_failed;
        free(node);
    }
    free(line.data);
    zmq_ctx_term(controller.context);
    close(child_events);
    return result;
}
