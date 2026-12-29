CC ?= gcc
CFLAGS ?= -O2 -std=gnu11 -Wall -Wextra -Isrc
LDFLAGS ?= -lm

SOURCES := $(wildcard src/*.c)
TARGET := build/tern

.PHONY: all clean test test-candidate bench

all: $(TARGET)

$(TARGET): $(SOURCES) src/tern.h
	mkdir -p build
	$(CC) $(CFLAGS) $(SOURCES) $(LDFLAGS) -o $(TARGET)

test: $(TARGET)
	bash tests/run_public.sh

test-candidate: $(TARGET)
	bash tests/run_added.sh

bench: $(TARGET)
	bash bench/run_bench.sh

clean:
	rm -rf build
