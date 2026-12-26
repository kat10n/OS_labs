/* Compile with -I pointing to the source directory. No server is started. */
#define main server_main
#include "server.c"
#undef main
#include <assert.h>

enum { SAMPLES = 1000 };

static void check_fleet(const Board *b) {
  int sizes[] = {80, 4, 3, 3, 2, 2, 2, 1, 1, 1, 1};
  for (int i = 0; i < 100; ++i) {
    int ship = b->ships[i];
    assert(ship <= 10 && b->shots[i] == 0);
    --sizes[ship];
    if (!ship)
      continue;
    for (int y = i / 10 - 1; y <= i / 10 + 1; ++y)
      for (int x = i % 10 - 1; x <= i % 10 + 1; ++x)
        if (x >= 0 && x < 10 && y >= 0 && y < 10) {
          int other = b->ships[10 * y + x];
          assert(!other || other == ship);
        }
  }
  for (int i = 0; i <= 10; ++i)
    assert(sizes[i] == 0);
}

int main(void) {
  static Board sequence[SAMPLES];
  srand(42);
  for (int i = 0; i < SAMPLES; ++i) {
    sequence[i] = make_board();
    check_fleet(&sequence[i]);
  }
  srand(42);
  int same = 0;
  for (int i = 0; i < SAMPLES; ++i) {
    Board repeat = make_board();
    same += memcmp(sequence[i].ships, repeat.ships, sizeof repeat.ships) == 0;
  }
  printf("Fleet counts, no touching ships, no shots: %d/%d passed\n", SAMPLES, SAMPLES);
  printf("Repeated sequence after srand(42): %d/%d identical boards\n", same, SAMPLES);
  assert(same == SAMPLES);
  return 0;
}
