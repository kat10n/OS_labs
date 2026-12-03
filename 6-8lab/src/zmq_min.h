#ifndef ZMQ_MIN_H
#define ZMQ_MIN_H

/* Подмножество C API libzmq.so.5 для систем без заголовка zmq.h. */
#include <stddef.h>

#define ZMQ_PAIR 0
#define ZMQ_LINGER 17
#define ZMQ_SNDTIMEO 28
#define ZMQ_POLLIN 1
#define ZMQ_POLLERR 4

typedef struct { _Alignas(void *) unsigned char data[64]; } zmq_msg_t;
typedef struct { void *socket; int fd; short events; short revents; } zmq_pollitem_t;

void *zmq_ctx_new(void);
int zmq_ctx_term(void *);
void *zmq_socket(void *, int);
int zmq_close(void *);
int zmq_bind(void *, const char *);
int zmq_connect(void *, const char *);
int zmq_setsockopt(void *, int, const void *, size_t);
int zmq_send(void *, const void *, size_t, int);
int zmq_msg_init(zmq_msg_t *);
int zmq_msg_recv(zmq_msg_t *, void *, int);
void *zmq_msg_data(zmq_msg_t *);
size_t zmq_msg_size(const zmq_msg_t *);
int zmq_msg_close(zmq_msg_t *);
int zmq_poll(zmq_pollitem_t *, int, long);

#endif
