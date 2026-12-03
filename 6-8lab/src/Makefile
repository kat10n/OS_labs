CC = gcc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2
LDLIBS = -l:libzmq.so.5

all: controller node

controller node: %: %.c common.c common.h zmq_min.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread $(LDFLAGS) -o $@ $< common.c $(LDLIBS)

clean:
	rm -f controller node

.PHONY: all clean

# Вставка нового первого узла во время длинного exec.
test: all
	@awk 'BEGIN { print "create 1 -1"; printf "exec 1 3000000"; \
	  for (i = 0; i < 3000000; i++) printf " 1"; \
	  print "\ncreate 2 -1\nexec 1 1 42\nexit" }' | \
	  (out=$$(timeout 12s ./controller) || exit 1; \
	   printf '%s\n' "$$out"; \
	   printf '%s\n' "$$out" | awk 'NR == 1 || NR == 3 { if ($$0 !~ /^Ok: [0-9]+$$/) exit 1 } \
	      NR == 2 && $$0 != "Ok:1: 3000000" { exit 1 } \
	      NR == 4 && $$0 != "Ok:1: 42" { exit 1 } END { if (NR != 4) exit 1 }')
.PHONY: test
