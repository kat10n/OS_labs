#include "common.h"

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { REQUEST_MS = 1200, DRAIN_MS = 5000 };

typedef struct Node {
    int id;
    pid_t pid;
    long long last;
    bool warned;
    size_t pending;
    struct Node *next;
} Node;

static Node root = {.id = NO_NODE};
static void *ctx, *first;
static char dir[] = "/tmp/oslab-XXXXXX";
static long long interval;
static size_t pending;
static volatile sig_atomic_t interrupted;
static bool lost_results;

static void on_signal(int sig)
{
    (void)sig;
    interrupted = 1;
}

static Node *find_node(int id)
{
    for (Node *n = &root; n; n = n->next)
        if (n->id == id)
            return n;
    return NULL;
}

static void fail_pending(Node *node)
{
    while (node->pending) {
        printf("Error:%d: Node is unavailable\n", node->id);
        --node->pending;
        --pending;
        lost_results = true;
    }
}

/* При обрыве списка недоступен и весь его хвост. Запись об узле
 * сохраняем для heartbit, а статус завершившегося процесса забираем. */
static void collect_exited(void)
{
    pid_t pid;
    while ((pid = waitpid(-1, NULL, WNOHANG)) > 0) {
        Node *node = root.next;
        while (node && node->pid != pid)
            node = node->next;
        if (node)
            node->pid = 0;
        for (; node; node = node->next)
            fail_pending(node);
    }
}

static void check_heartbeats(void)
{
    if (!interval)
        return;
    long long now = now_ms();
    for (Node *n = root.next; n; n = n->next) {
        if (!n->warned && now - n->last >= 4 * interval) {
            printf("Heartbit: node %d is unavailable now\n", n->id);
            n->warned = true;
        }
    }
}

/* Подтверждения, результаты и сигналы приходят по одному каналу. */
static bool receive_reply(const char *expected)
{
    char *msg = receive_text(first);
    if (!msg)
        return false;
    bool match = expected && strcmp(msg, expected) == 0;
    const char *rest = msg + 1;
    int id;
    if (*msg && read_id(&rest, &id)) {
        Node *node = find_node(id);
        if (node && *msg == 'H') {
            node->last = now_ms();
            node->warned = false;
        } else if (node && node->pending && (*msg == 'R' || *msg == 'E')) {
            printf("%s:%d:%s\n", *msg == 'R' ? "Ok" : "Error", id, rest);
            --node->pending;
            --pending;
        }
    }
    free(msg);
    return match;
}

static bool poll_reply(const char *expected)
{
    zmq_pollitem_t item = {first, 0, ZMQ_POLLIN, 0};
    bool matched = first && zmq_poll(&item, 1, 25) > 0 &&
                   (item.revents & ZMQ_POLLIN) && receive_reply(expected);
    check_heartbeats();
    return matched;
}

static bool request(int id, const char *command, long long value)
{
    static long long seq;
    char msg[96], expected[64];
    ++seq;
    snprintf(msg, sizeof(msg), "%s %d %lld %lld", command, id, seq, value);
    snprintf(expected, sizeof(expected), "A %d %lld", id, seq);
    if (!send_text(first, msg))
        return false;

    long long deadline = now_ms() + REQUEST_MS;
    while (!interrupted && now_ms() < deadline)
        if (poll_reply(expected))
            return true;
    return false;
}

/* Менять маршрут можно лишь после получения всех ответов.
 * При выходе продлеваем ожидание только при получении результата. */
static bool drain(bool exiting)
{
    long long deadline = now_ms() + DRAIN_MS;
    while (pending && first && !interrupted && now_ms() < deadline) {
        size_t before = pending;
        poll_reply(NULL);
        collect_exited();
        if (exiting && pending < before)
            deadline = now_ms() + DRAIN_MS;
    }
    return pending == 0;
}

static bool link_after(Node *parent, int next)
{
    if (parent == &root)
        return reconnect(&first, ctx, dir, next);
    return request(parent->id, "link", next);
}

/* PID принадлежит нашему дочернему процессу до waitpid. */
static void reap(Node *node)
{
    int status;
    long long deadline = now_ms() + 400;
    while (node->pid > 0) {
        pid_t pid = waitpid(node->pid, &status, WNOHANG);
        if (pid == node->pid || (pid < 0 && errno == ECHILD))
            break;
        if (now_ms() >= deadline) {
            kill(node->pid, SIGKILL);
            while (waitpid(node->pid, &status, 0) < 0 && errno == EINTR) {}
            break;
        }
        nanosleep(&(struct timespec){.tv_nsec = 10000000}, NULL);
    }
    char path[ADDRESS_SIZE];
    snprintf(path, sizeof(path), "%s/%d", dir, node->id);
    unlink(path);
    free(node);
}

static void create_node(int id, int parent_id)
{
    Node *parent = find_node(parent_id);
    if (find_node(id)) {
        puts("Error: Already exists");
        return;
    }
    if (!parent) {
        puts("Error: Parent not found");
        return;
    }
    collect_exited();
    if (!drain(false)) {
        puts("Error: Tasks are still running");
        return;
    }
    if (parent != &root && !request(parent_id, "ping", 0)) {
        puts("Error: Parent is unavailable");
        return;
    }

    Node *node = calloc(1, sizeof(*node));
    if (!node) {
        puts("Error: Out of memory");
        return;
    }
    node->id = id;
    node->next = parent->next;
    int next = node->next ? node->next->id : NO_NODE;
    char self[16];
    snprintf(self, sizeof(self), "%d", id);
    pid_t owner = getpid();
    node->pid = fork();
    if (node->pid == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) == -1 || getppid() != owner)
            _exit(1);
        execl("./node", "node", dir, self, (char *)NULL);
        _exit(1);
    }
    if (node->pid < 0) {
        free(node);
        puts("Error: fork");
        return;
    }

    /* Сначала подключаем нового соседа, затем возвращаем ему хвост списка. */
    if (!link_after(parent, id) || !request(id, "ping", 0) ||
        (next != NO_NODE && !request(id, "link", next)) ||
        (interval && !request(id, "heart", interval))) {
        kill(node->pid, SIGTERM);
        reap(node);
        link_after(parent, next);
        puts("Error: Node failed to start");
        return;
    }
    node->last = now_ms();
    parent->next = node;
    printf("Ok: %ld\n", (long)node->pid);
}

static void remove_node(int id)
{
    Node *parent = &root;
    while (parent->next && parent->next->id != id)
        parent = parent->next;
    Node *node = parent->next;
    if (!node) {
        puts("Error: Not found");
        return;
    }
    collect_exited();
    if (!drain(false)) {
        puts("Error: Tasks are still running");
        return;
    }
    if (!request(id, "stop", 0)) {
        puts("Error: Node is unavailable");
        return;
    }
    parent->next = node->next;
    reap(node);
    int next = parent->next ? parent->next->id : NO_NODE;
    puts(link_after(parent, next) ? "Ok" : "Error: Parent is unavailable");
}

static bool run(const char *line)
{
    char cmd[16];
    int pos = 0;
    if (sscanf(line, "%15s %n", cmd, &pos) != 1)
        return true;
    const char *args = line + pos;
    int id, parent = NO_NODE;
    if (strcmp(cmd, "exit") == 0 && at_end(args))
        return false;

    if (strcmp(cmd, "create") == 0) {
        if (!read_id(&args, &id) || id == NO_NODE ||
            (!at_end(args) && !read_id(&args, &parent)) || !at_end(args))
            puts("Error: Invalid id");
        else
            create_node(id, parent);
    } else if (strcmp(cmd, "remove") == 0) {
        if (!read_id(&args, &id) || !at_end(args))
            puts("Error: Invalid id");
        else
            remove_node(id);
    } else if (strcmp(cmd, "exec") == 0) {
        if (!read_id(&args, &id)) {
            puts("Error: Invalid id");
            return true;
        }
        Node *node = find_node(id);
        if (!node || node == &root)
            printf("Error:%d: Not found\n", id);
        else if (!request(id, "ping", 0) || !send_text(first, line))
            printf("Error:%d: Node is unavailable\n", id);
        else {
            ++node->pending;
            ++pending;
        }
    } else if (strcmp(cmd, "heartbit") == 0) {
        long long value;
        if (!number(&args, &value) || value <= 0 || value > LLONG_MAX / 4 || !at_end(args)) {
            puts("Error: Invalid time");
            return true;
        }
        interval = value;
        for (Node *n = root.next; n && !interrupted; n = n->next) {
            n->last = now_ms();
            n->warned = false;
            request(n->id, "heart", interval);
        }
        puts("Ok");
    } else {
        puts("Error: Unknown command");
    }
    return true;
}

/* Читаем stdin порциями. Неполная строка не блокирует приём ответов. */
static int command_loop(void)
{
    size_t used = 0, cap = 8192;
    char *buf = malloc(cap);
    if (!buf)
        return 1;
    int status = 0;
    while (!interrupted) {
        zmq_pollitem_t items[] = {
            {NULL, STDIN_FILENO, ZMQ_POLLIN, 0}, {first, 0, ZMQ_POLLIN, 0}
        };
        if (zmq_poll(items, first ? 2 : 1, 25) < 0) {
            if (errno == EINTR)
                continue;
            status = 1;
            break;
        }
        if (first && (items[1].revents & ZMQ_POLLIN))
            receive_reply(NULL);
        collect_exited();
        check_heartbeats();
        if (!(items[0].revents & (ZMQ_POLLIN | ZMQ_POLLERR)))
            continue;
        if (used == cap - 1) {
            char *larger = cap <= SIZE_MAX / 2 ? realloc(buf, cap * 2) : NULL;
            if (!larger) {
                status = 1;
                break;
            }
            buf = larger;
            cap *= 2;
        }
        ssize_t n = read(STDIN_FILENO, buf + used, cap - 1 - used);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            status = 1;
            break;
        }
        if (n == 0) {
            buf[used] = '\0';
            if (used)
                run(buf);
            break;
        }
        size_t begin = 0;
        for (size_t i = used; i < used + (size_t)n; ++i) {
            if (buf[i] != '\n')
                continue;
            buf[i] = '\0';
            if (interrupted || !run(buf + begin)) {
                free(buf);
                return 0;
            }
            begin = i + 1;
        }
        used = used + (size_t)n - begin;
        if (begin)
            memmove(buf, buf + begin, used);
    }
    free(buf);
    return status;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sigaction action = {.sa_handler = on_signal};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        return 1;
    }
    ctx = zmq_ctx_new();
    if (!ctx) {
        rmdir(dir);
        return 1;
    }

    int status = command_loop();
    if (!drain(true)) {
        for (Node *n = root.next; n; n = n->next)
            fail_pending(n);
        status = 1;
    }
    if (first)
        zmq_close(first);
    for (Node *n = root.next; n; n = n->next)
        if (n->pid > 0)
            kill(n->pid, SIGTERM);
    while (root.next) {
        Node *node = root.next;
        root.next = node->next;
        reap(node);
    }
    zmq_ctx_term(ctx);
    rmdir(dir);
    return status || lost_results;
}
