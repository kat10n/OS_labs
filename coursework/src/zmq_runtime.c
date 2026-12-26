/* Used on Linux when libzmq is installed only on the machine running the game.
 */
#include "zmq_api.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *library;
static void *(*context_new)(void);

/* Each program creates its context before calling any other ZeroMQ function. */
#define FORWARD(type, name, params, args)                                      \
  static type(*real_##name) params;                                            \
  type name params { return real_##name args; }

FORWARD(int, zmq_ctx_term, (void *ctx), (ctx))
FORWARD(void *, zmq_socket, (void *ctx, int type), (ctx, type))
FORWARD(int, zmq_close, (void *socket), (socket))
FORWARD(int, zmq_bind, (void *socket, const char *addr), (socket, addr))
FORWARD(int, zmq_connect, (void *socket, const char *addr), (socket, addr))
FORWARD(int, zmq_setsockopt, (void *s, int opt, const void *v, size_t n),
        (s, opt, v, n))
FORWARD(int, zmq_getsockopt, (void *s, int opt, void *v, size_t *n),
        (s, opt, v, n))
FORWARD(int, zmq_send, (void *s, const void *buf, size_t n, int flags),
        (s, buf, n, flags))
FORWARD(int, zmq_recv, (void *s, void *buf, size_t n, int flags),
        (s, buf, n, flags))
FORWARD(int, zmq_poll, (zmq_pollitem_t * items, int count, long timeout),
        (items, count, timeout))

static void unload_library(void) {
  dlclose(library);
  library = NULL;
}

/* POSIX dlsym returns void *. Copy the address without aliasing a function
 * pointer. */
#define RESOLVE(dest, name)                                                    \
  do {                                                                         \
    _Static_assert(sizeof(dest) == sizeof(void *), "Unsupported pointer ABI"); \
    void *symbol = dlsym(library, name);                                       \
    if (!symbol) {                                                             \
      fprintf(stderr, "В libzmq.so.5 отсутствует функция %s\n", name);         \
      unload_library();                                                        \
      return NULL;                                                             \
    }                                                                          \
    memcpy(&(dest), &symbol, sizeof(dest));                                    \
  } while (0)

void *zmq_ctx_new(void) {
  if (library)
    return context_new();
  library = dlopen("libzmq.so.5", RTLD_NOW | RTLD_LOCAL);
  if (!library) {
    fprintf(stderr, "Для запуска установите ZeroMQ (libzmq.so.5). %s\n",
            dlerror());
    return NULL;
  }
  RESOLVE(context_new, "zmq_ctx_new");
  RESOLVE(real_zmq_ctx_term, "zmq_ctx_term");
  RESOLVE(real_zmq_socket, "zmq_socket");
  RESOLVE(real_zmq_close, "zmq_close");
  RESOLVE(real_zmq_bind, "zmq_bind");
  RESOLVE(real_zmq_connect, "zmq_connect");
  RESOLVE(real_zmq_setsockopt, "zmq_setsockopt");
  RESOLVE(real_zmq_getsockopt, "zmq_getsockopt");
  RESOLVE(real_zmq_send, "zmq_send");
  RESOLVE(real_zmq_recv, "zmq_recv");
  RESOLVE(real_zmq_poll, "zmq_poll");
  if (atexit(unload_library) != 0) {
    unload_library();
    return NULL;
  }
  return context_new();
}
