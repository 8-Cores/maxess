CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic

.PHONY: all clean test
all: maxess

maxess: src/maxess.c
	$(CC) $(CFLAGS) -D_GNU_SOURCE -o $@ $<

clean:
	rm -f maxess

test: maxess
	@echo "Run tests/smoke.sh with a matching libil2cpp.so and global-metadata.dat"
