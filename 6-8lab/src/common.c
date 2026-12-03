#include "common.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* Требуем пробел или конец строки после числа, включая последний аргумент. */
bool number(const char **cursor, long long *result)
{
    char *end;
    errno = 0;
    long long value = strtoll(*cursor, &end, 10);
    if (end == *cursor || errno == ERANGE || (*end && !isspace((unsigned char)*end)))
        return false;
    *cursor = end;
    *result = value;
    return true;
}

bool read_id(const char **cursor, int *id)
{
    long long n;
    if (!number(cursor, &n) || n < INT_MIN || n > INT_MAX)
        return false;
    *id = (int)n;
    return true;
}

bool at_end(const char *cursor)
{
    while (isspace((unsigned char)*cursor))
        ++cursor;
    return *cursor == '\0';
}

static void address(char *buf, const char *dir, int id)
{
    snprintf(buf, ADDRESS_SIZE, "ipc://%s/%d", dir, id);
}

void *open_pair(void *ctx, const char *dir, int id, bool bind_here)
{
    char endpoint[ADDRESS_SIZE];
    address(endpoint, dir, id);
    void *s = zmq_socket(ctx, ZMQ_PAIR);
    if (!s)
        return NULL;
    int timeout = 200;
    if (zmq_setsockopt(s, ZMQ_LINGER, &timeout, sizeof(timeout)) == -1 ||
        zmq_setsockopt(s, ZMQ_SNDTIMEO, &timeout, sizeof(timeout)) == -1 ||
        (bind_here ? zmq_bind(s, endpoint) : zmq_connect(s, endpoint)) == -1) {
        zmq_close(s);
        return NULL;
    }
    return s;
}

bool reconnect(void **socket, void *ctx, const char *dir, int id)
{
    void *next = NULL;
    if (id != NO_NODE) {
        next = open_pair(ctx, dir, id, false);
        if (!next)
            return false;
    }
    if (*socket)
        zmq_close(*socket);
    *socket = next;
    return true;
}

bool send_text(void *socket, const char *text)
{
    return socket && zmq_send(socket, text, strlen(text), 0) >= 0;
}

/* zmq_msg_recv принимает сообщение целиком, в том числе длинный exec. */
char *receive_text(void *socket)
{
    zmq_msg_t msg;
    if (zmq_msg_init(&msg) == -1)
        return NULL;
    char *text = NULL;
    if (zmq_msg_recv(&msg, socket, 0) >= 0) {
        size_t n = zmq_msg_size(&msg);
        text = malloc(n + 1);
        if (text) {
            memcpy(text, zmq_msg_data(&msg), n);
            text[n] = '\0';
        }
    }
    zmq_msg_close(&msg);
    return text;
}
