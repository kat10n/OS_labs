#include "zmq_api.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NAME_MAXLEN 24
#define ID_MAXLEN 255
#define MSG_MAXLEN 4096

typedef struct {
  unsigned char ships[100], shots[100];
} Board;
typedef struct Player Player;
typedef struct Game Game;
typedef struct Score Score;
struct Player {
  char name[NAME_MAXLEN + 1];
  unsigned char id[ID_MAXLEN];
  size_t id_len;
  time_t seen;
  Game *game;
  Player *next;
};
struct Game {
  char name[NAME_MAXLEN + 1];
  Player *a, *b;
  Board ba, bb;
  int turn;
  Game *next;
};
struct Score {
  char name[NAME_MAXLEN + 1];
  unsigned wins, losses;
  Score *next;
};
typedef struct {
  void *socket;
  Player *players;
  Game *games;
  Score *scores;
  const char *score_path;
} Server;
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
static bool valid_name(const char *s) {
  size_t n = strlen(s);
  if (!n || n > NAME_MAXLEN)
    return false;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') || c == '_'))
      return false;
  }
  return true;
}
/* The destination includes one extra byte for the terminator. */
static bool copy_name(char dst[NAME_MAXLEN + 1], const char *src) {
  if (!valid_name(src))
    return false;
  memcpy(dst, src, strlen(src) + 1);
  return true;
}
static Player *find_player(Server *s, const char *name) {
  for (Player *p = s->players; p; p = p->next)
    if (strcmp(p->name, name) == 0)
      return p;
  return NULL;
}
static Player *find_identity(Server *s, const unsigned char *id, size_t len) {
  for (Player *p = s->players; p; p = p->next)
    if (p->id_len == len && memcmp(p->id, id, len) == 0)
      return p;
  return NULL;
}
static Game *find_game(Server *s, const char *name) {
  for (Game *g = s->games; g; g = g->next)
    if (strcmp(g->name, name) == 0)
      return g;
  return NULL;
}
static Score *find_score(Server *s, const char *name) {
  for (Score *p = s->scores; p; p = p->next)
    if (strcmp(p->name, name) == 0)
      return p;
  return NULL;
}
static Score *ensure_score(Server *s, const char *name) {
  Score *p = find_score(s, name);
  if (p)
    return p;
  p = calloc(1, sizeof(*p));
  if (!p)
    return NULL;
  if (!copy_name(p->name, name)) {
    free(p);
    return NULL;
  }
  p->next = s->scores;
  s->scores = p;
  return p;
}
static bool load_scores(Server *s) {
  FILE *f = fopen(s->score_path, "r");
  if (!f)
    return errno == ENOENT;
  char line[256], name[NAME_MAXLEN + 2], extra;
  unsigned long wins, losses;
  bool ok = true;
  while (fgets(line, sizeof line, f)) {
    if (!strchr(line, '\n') && !feof(f)) {
      ok = false;
      break;
    }
    if (sscanf(line, "%25s %lu %lu %c", name, &wins, &losses, &extra) != 3 ||
        !valid_name(name) || wins > 100000000 || losses > 100000000 ||
        find_score(s, name)) {
      ok = false;
      break;
    }
    Score *v = ensure_score(s, name);
    if (!v) {
      ok = false;
      break;
    }
    v->wins = (unsigned)wins;
    v->losses = (unsigned)losses;
  }
  if (ferror(f))
    ok = false;
  if (fclose(f) != 0)
    ok = false;
  return ok;
}
static bool save_scores(Server *s) {
  size_t len = strlen(s->score_path) + sizeof ".tmp.XXXXXX";
  char *tmp = malloc(len);
  if (!tmp)
    return false;
  snprintf(tmp, len, "%s.tmp.XXXXXX", s->score_path);
  int fd = mkstemp(tmp);
  if (fd == -1) {
    free(tmp);
    return false;
  }
  FILE *f = fdopen(fd, "w");
  if (!f) {
    close(fd);
    remove(tmp);
    free(tmp);
    return false;
  }
  bool ok = true;
  for (Score *v = s->scores; v; v = v->next)
    if (fprintf(f, "%s %u %u\n", v->name, v->wins, v->losses) < 0)
      ok = false;
  if (fflush(f) != 0)
    ok = false;
  if (fclose(f) != 0)
    ok = false;
  if (ok && rename(tmp, s->score_path) != 0)
    ok = false;
  if (!ok)
    remove(tmp);
  free(tmp);
  return ok;
}
static Board make_board(void) {
  const int lengths[] = {4, 3, 3, 2, 2, 2, 1, 1, 1, 1};
  for (;;) {
    Board b = {0};
    bool ok = true;
    for (int ship = 0; ship < 10; ship++) {
      int len = lengths[ship];
      bool placed = false;
      for (int attempt = 0; attempt < 1000 && !placed; attempt++) {
        int x = rand() % 10, y = rand() % 10, dx = rand() % 2, dy = 1 - dx;
        if (x + dx * (len - 1) >= 10 || y + dy * (len - 1) >= 10)
          continue;
        bool free_cells = true;
        for (int k = 0; k < len; k++)
          for (int oy = -1; oy <= 1; oy++)
            for (int ox = -1; ox <= 1; ox++) {
              int nx = x + k * dx + ox, ny = y + k * dy + oy;
              if (nx >= 0 && nx < 10 && ny >= 0 && ny < 10 &&
                  b.ships[ny * 10 + nx])
                free_cells = false;
            }
        if (!free_cells)
          continue;
        for (int k = 0; k < len; k++)
          b.ships[(y + k * dy) * 10 + x + k * dx] = (unsigned char)(ship + 1);
        placed = true;
      }
      if (!placed) {
        ok = false;
        break;
      }
    }
    if (ok)
      return b;
  }
}
static void send_id(Server *s, const unsigned char *id, size_t len,
                    const char *message) {
  if (zmq_send(s->socket, id, len, Z_SNDMORE) < 0 ||
      zmq_send(s->socket, message, strlen(message), 0) < 0)
    fprintf(stderr, "Ошибка отправки\n");
}
static void notify(Server *s, const Player *p, const char *msg) {
  if (p)
    send_id(s, p->id, p->id_len, msg);
}
static bool render(const Board *b, bool own, char *out, size_t cap) {
  int header = snprintf(out, cap, "   A B C D E F G H I J\n");
  if (header < 0 || (size_t)header >= cap)
    return false;
  size_t n = (size_t)header;
  for (int y = 0; y < 10; y++) {
    int w = snprintf(out + n, cap - n, "%2d ", y + 1);
    /* Reserve two characters per cell and the terminating NUL. */
    if (w < 0 || (size_t)w >= cap - n || cap - n - (size_t)w < 21)
      return false;
    n += (size_t)w;
    for (int x = 0; x < 10; x++) {
      int i = y * 10 + x;
      char c = b->shots[i] ? (b->ships[i] ? 'X' : 'o')
                           : (own && b->ships[i] ? '#' : '.');
      out[n++] = c;
      out[n++] = x == 9 ? '\n' : ' ';
    }
    out[n] = '\0';
  }
  return true;
}
static void show(Server *s, Player *p) {
  if (!p || !p->game)
    return;
  Game *g = p->game;
  bool first = p == g->a;
  Player *other = first ? g->b : g->a;
  char mine[400], their[400], msg[1400];
  if (!render(first ? &g->ba : &g->bb, true, mine, sizeof mine) ||
      !render(first ? &g->bb : &g->ba, false, their, sizeof their)) {
    notify(s, p, "Ошибка вывода поля.");
    return;
  }
  snprintf(msg, sizeof msg,
           "Игра: %s; соперник: %s\nВаше поле (# — корабль, X — попадание, o — "
           "промах):\n%sПоле соперника:\n%s%s",
           g->name, other ? other->name : "ожидание", mine, their,
           !other ? "Ожидаем второго игрока."
                  : ((g->turn == 0) == first ? "Ваш ход: /shot A1"
                                             : "Ход соперника."));
  notify(s, p, msg);
}
static void remove_game(Server *s, Game *g) {
  Game **at = &s->games;
  while (*at && *at != g)
    at = &(*at)->next;
  if (*at) {
    *at = g->next;
    free(g);
  }
}
static void leave_game(Server *s, Player *p) {
  Game *g = p->game;
  if (!g)
    return;
  Player *other = p == g->a ? g->b : g->a;
  p->game = NULL;
  if (other) {
    other->game = NULL;
    notify(s, other,
           "Соперник покинул игру. Игра отменена, статистика не изменена.");
  }
  remove_game(s, g);
}
static void remove_player(Server *s, Player *p) {
  leave_game(s, p);
  Player **at = &s->players;
  while (*at && *at != p)
    at = &(*at)->next;
  if (*at) {
    *at = p->next;
    free(p);
  }
}
static void handle_shot(Server *s, Player *p, const char *arg, bool extra) {
  Game *g = p->game;
  if (!g || !g->b) {
    notify(s, p, "Игра ещё не началась.");
    return;
  }
  bool first = p == g->a;
  if ((g->turn == 0) != first) {
    notify(s, p, "Сейчас ход соперника.");
    return;
  }
  size_t n = strlen(arg);
  char col = arg[0];
  if (col >= 'a' && col <= 'j')
    col = (char)(col - 'a' + 'A');
  bool single = n == 2 && arg[1] >= '1' && arg[1] <= '9';
  bool ten = n == 3 && arg[1] == '1' && arg[2] == '0';
  if (extra || col < 'A' || col > 'J' || !(single || ten)) {
    notify(s, p, "Координата: A1…J10.");
    return;
  }
  int y = ten ? 9 : arg[1] - '1', x = col - 'A';
  Board *b = first ? &g->bb : &g->ba;
  int pos = y * 10 + x;
  if (b->shots[pos]) {
    notify(s, p, "В эту клетку уже стреляли.");
    return;
  }
  b->shots[pos] = 1;
  bool hit = b->ships[pos] != 0;
  Player *enemy = first ? g->b : g->a;
  char msg[256];
  snprintf(msg, sizeof msg, "%s стреляет в %s: %s", p->name, arg,
           hit ? "попадание" : "мимо");
  notify(s, p, msg);
  notify(s, enemy, msg);
  bool won = true;
  for (int k = 0; k < 100; k++)
    if (b->ships[k] && !b->shots[k])
      won = false;
  if (won) {
    Score *winner = ensure_score(s, p->name),
          *loser = ensure_score(s, enemy->name);
    bool saved = false;
    if (winner && loser && winner->wins < 100000000 &&
        loser->losses < 100000000) {
      winner->wins++;
      loser->losses++;
      saved = save_scores(s);
      if (!saved) {
        winner->wins--;
        loser->losses--;
      }
    }
    if (saved) {
      notify(s, p, "Победа! Статистика сохранена.");
      notify(s, enemy, "Поражение. Статистика сохранена.");
    } else {
      notify(s, p, "Победа! ОШИБКА сохранения статистики.");
      notify(s, enemy, "Поражение. ОШИБКА сохранения статистики.");
      fprintf(stderr, "Ошибка записи статистики\n");
    }
    p->game = NULL;
    enemy->game = NULL;
    remove_game(s, g);
  } else {
    if (!hit)
      g->turn = 1 - g->turn;
    show(s, p);
    show(s, enemy);
  }
}
static void process(Server *s, const unsigned char *id, size_t id_len,
                    char *cmd) {
  char action[64] = "", arg[128] = "", extra[2] = "";
  int fields = sscanf(cmd, "%63s %127s %1s", action, arg, extra);
  bool has_extra = fields > 2;
  if (strcmp(action, "HELLO") == 0) {
    if (!valid_name(arg) || has_extra) {
      send_id(s, id, id_len, "Логин: 1–24 символа A-Z, a-z, 0-9 или _.");
      return;
    }
    if (find_identity(s, id, id_len)) {
      send_id(s, id, id_len, "Этот клиент уже вошёл.");
      return;
    }
    if (find_player(s, arg)) {
      send_id(s, id, id_len, "Логин уже занят.");
      return;
    }
    Player *p = calloc(1, sizeof(*p));
    if (!p) {
      send_id(s, id, id_len, "Недостаточно памяти.");
      return;
    }
    if (!copy_name(p->name, arg)) {
      free(p);
      return;
    }
    memcpy(p->id, id, id_len);
    p->id_len = id_len;
    p->seen = now_seconds();
    p->next = s->players;
    s->players = p;
    char msg[256];
    snprintf(msg, sizeof msg, "OK Добро пожаловать, %s! Введите /help.", arg);
    notify(s, p, msg);
    return;
  }
  Player *p = find_identity(s, id, id_len);
  if (!p) {
    send_id(s, id, id_len,
            "ERR LOGIN Сеанс завершён. Запустите клиент заново.");
    return;
  }
  p->seen = now_seconds();
  if (fields > 1 &&
      (strcmp(action, "/help") == 0 || strcmp(action, "/list") == 0 ||
       strcmp(action, "/board") == 0 || strcmp(action, "/leave") == 0 ||
       strcmp(action, "/quit") == 0 || strcmp(action, "PING") == 0)) {
    notify(s, p, "Эта команда не принимает аргументов.");
    return;
  }
  if (strcmp(action, "PING") == 0)
    return;
  if (strcmp(action, "/help") == 0)
    notify(s, p,
           "Команды: /create имя, /join имя, /list, /shot A1, /board, /stats "
           "[логин], /leave, /quit. Имена: латинские буквы, цифры и _.\nПоле "
           "10x10; флот 4, 3, 3, 2, 2, 2, 1, 1, 1, 1. При попадании ход "
           "сохраняется.");
  else if (strcmp(action, "/create") == 0) {
    if (!valid_name(arg) || has_extra)
      notify(s, p, "Укажите корректное имя игры.");
    else if (p->game)
      notify(s, p, "Вы уже в игре.");
    else if (find_game(s, arg))
      notify(s, p, "Игра с таким именем уже существует.");
    else {
      Game *g = calloc(1, sizeof(*g));
      if (!g) {
        notify(s, p, "Недостаточно памяти.");
        return;
      }
      if (!copy_name(g->name, arg)) {
        free(g);
        return;
      }
      g->a = p;
      g->ba = make_board();
      g->next = s->games;
      s->games = g;
      p->game = g;
      show(s, p);
    }
  } else if (strcmp(action, "/join") == 0) {
    Game *g = find_game(s, arg);
    if (has_extra || !g)
      notify(s, p, "Игра не найдена.");
    else if (p->game)
      notify(s, p, "Вы уже в игре.");
    else if (g->b)
      notify(s, p, "Игра заполнена.");
    else {
      g->b = p;
      g->bb = make_board();
      p->game = g;
      show(s, g->a);
      show(s, p);
    }
  } else if (strcmp(action, "/list") == 0) {
    char msg[MSG_MAXLEN] = "Игры в ожидании:";
    size_t used = strlen(msg);
    for (Game *g = s->games; g; g = g->next)
      if (!g->b) {
        size_t l = strlen(g->name);
        if (used + l + 2 >= sizeof msg)
          break;
        msg[used++] = ' ';
        memcpy(msg + used, g->name, l + 1);
        used += l;
      }
    notify(s, p, msg);
  } else if (strcmp(action, "/board") == 0) {
    if (!p->game)
      notify(s, p, "Вы не в игре.");
    else
      show(s, p);
  } else if (strcmp(action, "/stats") == 0) {
    const char *name = *arg ? arg : p->name;
    if (!valid_name(name) || has_extra)
      notify(s, p, "Некорректный логин.");
    else {
      Score *v = find_score(s, name);
      char msg[256];
      snprintf(msg, sizeof msg, "Статистика %s: победы=%u, поражения=%u", name,
               v ? v->wins : 0, v ? v->losses : 0);
      notify(s, p, msg);
    }
  } else if (strcmp(action, "/leave") == 0 || strcmp(action, "/quit") == 0) {
    leave_game(s, p);
    notify(s, p, "Игра покинута.");
    if (strcmp(action, "/quit") == 0)
      remove_player(s, p);
  } else if (strcmp(action, "/shot") == 0)
    handle_shot(s, p, arg, has_extra);
  else
    notify(s, p, "Неизвестная команда. Введите /help.");
}
static void cleanup(Server *s) {
  while (s->players)
    remove_player(s, s->players);
  while (s->scores) {
    Score *n = s->scores->next;
    free(s->scores);
    s->scores = n;
  }
}
int main(int argc, char **argv) {
  const char *endpoint = argc > 1 ? argv[1] : "tcp://127.0.0.1:5555";
  Server s = {0};
  s.score_path = argc > 2 ? argv[2] : "stats.txt";
  if (!load_scores(&s)) {
    fprintf(stderr, "Не удалось прочитать файл статистики: %s\n", s.score_path);
    cleanup(&s);
    return 1;
  }
  void *ctx = zmq_ctx_new();
  if (!ctx) {
    fprintf(stderr, "Ошибка ZeroMQ context\n");
    cleanup(&s);
    return 1;
  }
  s.socket = zmq_socket(ctx, Z_ROUTER);
  if (!s.socket) {
    fprintf(stderr, "Ошибка ZeroMQ socket\n");
    zmq_ctx_term(ctx);
    cleanup(&s);
    return 1;
  }
  int linger = 0, timeout = 1000;
  if (zmq_setsockopt(s.socket, Z_LINGER, &linger, sizeof linger) ||
      zmq_setsockopt(s.socket, Z_SNDTIMEO, &timeout, sizeof timeout) ||
      zmq_bind(s.socket, endpoint) != 0) {
    fprintf(stderr, "Не удалось открыть %s\n", endpoint);
    zmq_close(s.socket);
    zmq_ctx_term(ctx);
    cleanup(&s);
    return 1;
  }
  signal(SIGINT, stop);
  signal(SIGTERM, stop);
  srand((unsigned)time(NULL) ^ (unsigned)getpid());
  printf("Сервер слушает %s; статистика: %s\n", endpoint, s.score_path);
  fflush(stdout);
  int status = 0;
  while (!stopping) {
    zmq_pollitem_t item = {s.socket, 0, Z_POLLIN, 0};
    int rc = zmq_poll(&item, 1, 500);
    if (rc < 0) {
      if (errno == EINTR)
        continue;
      perror("zmq_poll");
      status = 1;
      break;
    }
    if (item.revents & Z_POLLIN) {
      unsigned char id[ID_MAXLEN];
      char buf[MSG_MAXLEN + 1];
      int ni = zmq_recv(s.socket, id, sizeof id, 0), more = 0;
      size_t ms = sizeof more;
      if (ni < 0)
        continue;
      if (zmq_getsockopt(s.socket, Z_RCVMORE, &more, &ms) != 0) {
        status = 1;
        break;
      }
      if (!more)
        continue;
      int n = zmq_recv(s.socket, buf, MSG_MAXLEN, 0);
      if (n < 0 || zmq_getsockopt(s.socket, Z_RCVMORE, &more, &ms) != 0) {
        status = 1;
        break;
      }
      bool multipart = more != 0;
      while (more) {
        char discard[MSG_MAXLEN];
        if (zmq_recv(s.socket, discard, sizeof discard, 0) < 0 ||
            zmq_getsockopt(s.socket, Z_RCVMORE, &more, &ms) != 0) {
          status = 1;
          break;
        }
      }
      if (status)
        break;
      if (ni > 0 && ni <= ID_MAXLEN) {
        if (multipart)
          send_id(&s, id, (size_t)ni, "Ожидается одна часть команды.");
        else if (n > MSG_MAXLEN)
          send_id(&s, id, (size_t)ni, "Слишком длинная команда.");
        else if (memchr(buf, '\0', (size_t)n))
          send_id(&s, id, (size_t)ni, "Команда содержит недопустимый символ.");
        else {
          buf[n] = '\0';
          process(&s, id, (size_t)ni, buf);
        }
      }
    }
    time_t now = now_seconds();
    Player *p = s.players;
    while (p) {
      Player *next = p->next;
      if (now - p->seen > 20)
        remove_player(&s, p);
      p = next;
    }
  }
  cleanup(&s);
  zmq_close(s.socket);
  zmq_ctx_term(ctx);
  return status;
}
