CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -O2

all: lib1.so lib2.so program1 program2

lib1.so: lib1.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ lib1.c -lm
lib2.so: lib2.c contract.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ lib2.c -lm
program1: program1.c contract.h lib1.so
	$(CC) $(CFLAGS) -o $@ program1.c -L. -l1 -Wl,-rpath,'$$ORIGIN'
program2: program2.c contract.h
	$(CC) $(CFLAGS) -o $@ program2.c -ldl
clean:
	rm -f lib1.so lib2.so program1 program2
.PHONY: all clean
