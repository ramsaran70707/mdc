CC      ?= cc
CFLAGS  ?= -O2
WARN     = -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
SRC      = src/markdown.c src/buf.c

.PHONY: all test asan fuzz clean

all: mdc

mdc: $(SRC) src/main.c src/*.h
	$(CC) $(CFLAGS) $(WARN) -o $@ $(SRC) src/main.c

build/test: $(SRC) tests/test.c src/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(WARN) -Isrc -o $@ $(SRC) tests/test.c

test: build/test
	./build/test

# Run the tests (including the random-input stress test) under AddressSanitizer
# and UndefinedBehaviorSanitizer to catch memory errors.
asan:
	@mkdir -p build
	$(CC) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(WARN) -Wno-format-truncation -Isrc \
		-o build/test-asan $(SRC) tests/test.c
	./build/test-asan --stress

clean:
	rm -rf mdc build
