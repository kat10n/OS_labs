#include "common.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct Task {
    char *message;
    const char *args;  /* начало чисел внутри message */
    char reply[96];
    struct Task *next;
} Task;

typedef struct {
    Task *head, *tail;
} Queue;

static int id;
static Queue tasks, results;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static bool finish;

/* Обе операции с очередью вызываются под lock. */
static void push(Queue *q, Task *t)
{
    t->next = NULL;
    if (q->tail)
        q->tail->next = t;
    else
        q->head = t;
    q->tail = t;
}

static Task *pop(Queue *q)
{
    Task *t = q->head;
    if (t) {
        q->head = t->next;
        if (!q->head)
            q->tail = NULL;
    }
    return t;
}

static void calculate(Task *task)
{
    const char *args = task->args;
    long long n, x, sum = 0;
    bool valid = number(&args, &n) && n >= 1 && n <= 100000000;
    for (long long i = 0; valid && i < n; ++i) {
        if (!number(&args, &x)) {
            valid = false;
        } else if ((x > 0 && sum > LLONG_MAX - x) ||
                   (x < 0 && sum < LLONG_MIN - x)) {
            snprintf(task->reply, sizeof(task->reply), "E %d sum overflow", id);
            return;
        } else {
            sum += x;
        }
    }
    if (valid && at_end(args))
        snprintf(task->reply, sizeof(task->reply), "R %d %lld", id, sum);
    else
        snprintf(task->reply, sizeof(task->reply), "E %d invalid numbers", id);
}

static void *calculator(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!tasks.head && !finish)
            pthread_cond_wait(&ready, &lock);
        if (!tasks.head)
            break;
        Task *task = pop(&tasks);
        pthread_mutex_unlock(&lock);

        calculate(task);
        free(task->message);

        pthread_mutex_lock(&lock);
        push(&results, task);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

/* Только основной поток работает с сокетами. */
static void send_results(void *up)
{
    pthread_mutex_lock(&lock);
    Task *list = results.head;
    results = (Queue){0};
    pthread_mutex_unlock(&lock);
    while (list) {
        Task *t = list;
        list = t->next;
        if (!send_text(up, t->reply))
            perror("node: send result");
        free(t);
    }
}

static void forward(void *from, void *to)
{
    char *message = receive_text(from);
    if (message && !send_text(to, message))
        perror("node: forward");
    free(message);
}

/* Очередь забирает сообщение целиком. Копировать строку с числами не нужно. */
static void submit(void *up, char *message, const char *args)
{
    Task *task = malloc(sizeof(*task));
    if (!task) {
        char reply[64];
        snprintf(reply, sizeof(reply), "E %d out of memory", id);
        send_text(up, reply);
        free(message);
        return;
    }
    task->message = message;
    task->args = args;
    pthread_mutex_lock(&lock);
    push(&tasks, task);
    pthread_cond_signal(&ready);
    pthread_mutex_unlock(&lock);
}

typedef struct {
    void *ctx, *up, *down;
    const char *dir;
    long long interval, last;
    bool running;
} Node;

static void control(Node *node, const char *cmd, const char *args)
{
    long long seq, value;
    if (!number(&args, &seq) || !number(&args, &value))
        return;
    if (strcmp(cmd, "link") == 0) {
        if (!reconnect(&node->down, node->ctx, node->dir, (int)value))
            return;
    } else if (strcmp(cmd, "heart") == 0) {
        node->interval = value;
        node->last = now_ms();
    } else if (strcmp(cmd, "stop") == 0) {
        node->running = false;
    } else if (strcmp(cmd, "ping") != 0) {
        return;
    }

    char reply[64];
    snprintf(reply, sizeof(reply), "A %d %lld", id, seq);
    send_text(node->up, reply);
}

static void handle_message(Node *node, char *message)
{
    char cmd[16];
    int pos = 0, target;
    sscanf(message, "%15s %n", cmd, &pos);
    const char *args = message + pos;
    if (pos && read_id(&args, &target)) {
        if (target != id) {
            if (!send_text(node->down, message))
                fprintf(stderr, "node %d: cannot reach %d\n", id, target);
        } else if (strcmp(cmd, "exec") == 0) {
            submit(node->up, message, args);
            return;
        } else {
            control(node, cmd, args);
        }
    }
    free(message);
}

static int event_loop(Node *node)
{
    while (node->running) {
        zmq_pollitem_t items[] = {
            {node->up, 0, ZMQ_POLLIN, 0}, {node->down, 0, ZMQ_POLLIN, 0}
        };
        int timeout = 10;
        if (node->interval > 0 && node->interval < timeout)
            timeout = (int)node->interval;
        if (zmq_poll(items, node->down ? 2 : 1, timeout) < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        if (node->down && (items[1].revents & ZMQ_POLLIN))
            forward(node->down, node->up);
        if (items[0].revents & ZMQ_POLLIN) {
            char *message = receive_text(node->up);
            if (!message)
                return 1;
            handle_message(node, message);
        }
        send_results(node->up);
        if (node->interval && now_ms() - node->last >= node->interval) {
            char heartbeat[48];
            snprintf(heartbeat, sizeof(heartbeat), "H %d", id);
            send_text(node->up, heartbeat);
            node->last = now_ms();
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 1;
    const char *self = argv[2];
    if (!read_id(&self, &id) || !at_end(self) || id == NO_NODE)
        return 1;

    Node node = {.ctx = zmq_ctx_new(), .dir = argv[1], .running = true};
    if (!node.ctx)
        return 1;
    node.up = open_pair(node.ctx, node.dir, id, true);
    int status = 1;
    pthread_t worker;
    if (node.up && pthread_create(&worker, NULL, calculator, NULL) == 0) {
        status = event_loop(&node);
        pthread_mutex_lock(&lock);
        finish = true;
        pthread_cond_signal(&ready);
        pthread_mutex_unlock(&lock);
        pthread_join(worker, NULL);
        send_results(node.up);
    }
    if (node.down)
        zmq_close(node.down);
    if (node.up) {
        zmq_close(node.up);
        char path[ADDRESS_SIZE];
        snprintf(path, sizeof(path), "%s/%d", node.dir, id);
        unlink(path);
    }
    zmq_ctx_term(node.ctx);
    return status;
}
