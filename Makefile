CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -pedantic

gramma: src/*.c src/gramma.h
	$(CC) $(CFLAGS) -o $@ src/*.c

test: gramma
	sh tests/run.sh

clean:
	rm -f gramma

.PHONY: test clean
