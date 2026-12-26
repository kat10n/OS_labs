#ifndef ZMQ_API_H
#define ZMQ_API_H
#include <stddef.h>
void *zmq_ctx_new(void);
int zmq_ctx_term(void *);
void *zmq_socket(void *, int);
int zmq_close(void *);
int zmq_bind(void *, const char *);
int zmq_connect(void *, const char *);
int zmq_setsockopt(void *, int, const void *, size_t);
int zmq_getsockopt(void *, int, void *, size_t *);
int zmq_send(void *, const void *, size_t, int);
int zmq_recv(void *, void *, size_t, int);
typedef struct {
  void *socket;
  int fd;
  short events;
  short revents;
} zmq_pollitem_t;
int zmq_poll(zmq_pollitem_t *, int, long);
enum {
  Z_ROUTER = 6,
  Z_DEALER = 5,
  Z_LINGER = 17,
  Z_RCVTIMEO = 27,
  Z_SNDTIMEO = 28,
  Z_RCVMORE = 13,
  Z_SNDMORE = 2,
  Z_POLLIN = 1,
  Z_POLLERR = 4
};
#endif
