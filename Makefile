CC    ?= cc
BUILD ?= debug

CFLAGS_COMMON   := -std=c11 -Wall -Wextra -Werror -Wconversion -Wshadow -ffp-contract=off -Iinclude
CFLAGS_debug    := -O0 -g -fsanitize=address,undefined
CFLAGS_release  := -O2 -DNDEBUG
LDFLAGS_debug   := -fsanitize=address,undefined
LDFLAGS_release :=

CFLAGS  := $(CFLAGS_COMMON) $(CFLAGS_$(BUILD))
LDFLAGS := $(LDFLAGS_$(BUILD))

SRC     := src/can_signal.c src/can_sched.c
TESTSRC := $(wildcard tests/test_*.c)
TESTBIN := $(patsubst tests/%.c,build/%,$(TESTSRC))

.PHONY: all test clean
all: $(TESTBIN)

build:
	mkdir -p build

build/%: tests/%.c $(SRC) | build
	$(CC) $(CFLAGS) -o $@ $< $(SRC) -lm $(LDFLAGS)

test: $(TESTBIN)
	@for t in $(TESTBIN); do echo "== $$t"; ./$$t || exit 1; done

clean:
	rm -rf build

build/sweep_a: tools/sweep_a.c $(SRC) | build
	$(CC) $(CFLAGS) -o $@ $< $(SRC) -lm $(LDFLAGS)

.PHONY: sweep
sweep: build/sweep_a
	python3 tools/sweep_a.py

build/sweep_phys: tools/sweep_phys.c $(SRC) | build
	$(CC) $(CFLAGS) -o $@ $< $(SRC) -lm $(LDFLAGS)

.PHONY: sweep-b
sweep-b: build/sweep_phys
	python3 tools/sweep_b.py

# Linux only: uses SocketCAN.
build/can_node: app/can_node.c $(SRC) | build
	$(CC) $(CFLAGS) -o $@ $< $(SRC) -lm $(LDFLAGS)

.PHONY: node
node: build/can_node
