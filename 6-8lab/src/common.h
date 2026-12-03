#ifndef COMMON_H
#define COMMON_H

#include "zmq_min.h"
#include <stdbool.h>

#define NO_NODE (-1)
#define ADDRESS_SIZE 128

long long now_ms(void);
bool number(const char **cursor, long long *result);
bool read_id(const char **cursor, int *id);
bool at_end(const char *cursor);
void *open_pair(void *ctx, const char *dir, int id, bool bind_here);
bool reconnect(void **socket, void *ctx, const char *dir, int id);
bool send_text(void *socket, const char *text);
char *receive_text(void *socket);

#endif
