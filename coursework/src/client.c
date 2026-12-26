#include "zmq_api.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stopping = 0;
static void stop(int sig) {
  (void)sig;
  stopping = 1;
}
static time_t now_seconds(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    return 0;
  return ts.tv_sec;
}
static void send_text(void *socket, const char *text) {
  if (zmq_send(socket, text, strlen(text), 0) < 0)
    fprintf(stderr, "Ошибка отправки\n");
}
static int read_login(char *buf, size_t cap) {
  size_t n = 0;
  char c;
  printf("Логин: ");
  fflush(stdout);
  for (;;) {
    ssize_t r = read(STDIN_FILENO, &c, 1);
    if (r <= 0)
      return -1;
    if (c == '\n')
      break;
    if (c != '\r') {
      if (n + 1 >= cap)
        return -1;
      buf[n++] = c;
    }
  }
  buf[n] = '\0';
  return 0;
}
int main(int argc, char **argv) {
  const char *endpoint = argc > 1 ? argv[1] : "tcp://127.0.0.1:5555";
  char entered[128];
  if (argc <= 2 && read_login(entered, sizeof entered) != 0)
    return 1;
  const char *login = argc > 2 ? argv[2] : entered;
  size_t len = strlen(login);
  if (len == 0 || len > 24 ||
      strspn(
          login,
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
          len) {
    fputs("Логин должен содержать 1–24 латинские буквы, цифры или _.\n",
          stderr);
    return 1;
  }
  void *ctx = zmq_ctx_new();
  if (!ctx) {
    fprintf(stderr, "Ошибка ZeroMQ context\n");
    return 1;
  }
  void *socket = zmq_socket(ctx, Z_DEALER);
  if (!socket) {
    fprintf(stderr, "Ошибка ZeroMQ socket\n");
    zmq_ctx_term(ctx);
    return 1;
  }
  int linger = 1000, timeout = 1000, login_timeout = 5000;
  if (zmq_setsockopt(socket, Z_LINGER, &linger, sizeof linger) ||
      zmq_setsockopt(socket, Z_SNDTIMEO, &timeout, sizeof timeout) ||
      zmq_setsockopt(socket, Z_RCVTIMEO, &login_timeout,
                     sizeof login_timeout) ||
      zmq_connect(socket, endpoint) != 0) {
    fprintf(stderr, "Ошибка подключения\n");
    zmq_close(socket);
    zmq_ctx_term(ctx);
    return 1;
  }
  char hello[160];
  snprintf(hello, sizeof hello, "HELLO %s", login);
  send_text(socket, hello);
  /* Do not accept commands or send PING until the server confirms login. */
  char reply[512];
  int count = zmq_recv(socket, reply, sizeof reply - 1, 0);
  if (count >= (int)sizeof reply || count < 3 || memcmp(reply, "OK ", 3) != 0) {
    if (count > 0 && count < (int)sizeof reply)
      fprintf(stderr, "%.*s\n", count, reply);
    else
      fputs("Сервер не подтвердил вход за 5 секунд. Проверьте адрес и запуск "
            "сервера.\n",
            stderr);
    zmq_close(socket);
    zmq_ctx_term(ctx);
    return 1;
  }
  reply[count] = '\0';
  signal(SIGINT, stop);
  signal(SIGTERM, stop);
  time_t ping = now_seconds();
  printf("%s\n", reply + 3);
  fflush(stdout);
  char pending[4097];
  size_t used = 0;
  int discard = 0, quit_sent = 0, status = 0;
  while (!stopping) {
    zmq_pollitem_t items[2] = {{socket, 0, Z_POLLIN, 0},
                               {NULL, STDIN_FILENO, Z_POLLIN, 0}};
    int r = zmq_poll(items, 2, 250);
    if (r < 0) {
      if (errno == EINTR)
        continue;
      perror("zmq_poll");
      status = 1;
      break;
    }
    if (items[0].revents & Z_POLLIN) {
      char buf[16385];
      int n = zmq_recv(socket, buf, sizeof buf - 1, 0);
      if (n >= 0 && n < (int)sizeof buf) {
        buf[n] = '\0';
        if (strncmp(buf, "ERR LOGIN ", 10) == 0) {
          fprintf(stderr, "%s\n", buf + 10);
          status = 1;
          break;
        }
        printf("%s\n", buf);
        fflush(stdout);
      }
    }
    if (items[1].revents & (Z_POLLIN | Z_POLLERR)) {
      char input[1024];
      ssize_t n = read(STDIN_FILENO, input, sizeof input);
      if (n <= 0) {
        send_text(socket, "/quit");
        quit_sent = 1;
        break;
      }
      for (ssize_t i = 0; i < n; i++) {
        char c = input[i];
        if (c == '\n') {
          if (discard) {
            fprintf(stderr,
                    "Слишком длинная команда или недопустимый символ\n");
            discard = 0;
            used = 0;
            continue;
          }
          while (used && strchr(" \t\r\v\f", pending[used - 1]))
            used--;
          pending[used] = '\0';
          char *command = pending + strspn(pending, " \t\r\v\f");
          if (*command)
            send_text(socket, command);
          if (strcmp(command, "/quit") == 0) {
            quit_sent = 1;
            stopping = 1;
            break;
          }
          used = 0;
        } else if (!discard) {
          if (c != '\0' && used + 1 < sizeof pending)
            pending[used++] = c;
          else {
            discard = 1;
            used = 0;
          }
        }
      }
    }
    if (!stopping && now_seconds() - ping >= 3) {
      send_text(socket, "PING");
      ping = now_seconds();
    }
  }
  if (stopping && !quit_sent)
    send_text(socket, "/quit");
  zmq_close(socket);
  zmq_ctx_term(ctx);
  return status;
}
