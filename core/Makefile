# libmirror — macOS build for unit tests and the CLI (iOS builds: ../build.sh on SERV2).
OPENSSL ?= /usr/local/opt/openssl@3
CC ?= clang
CFLAGS += -std=gnu99 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
          -Iinclude -I$(OPENSSL)/include
LIBS = $(OPENSSL)/lib/libssl.a $(OPENSSL)/lib/libcrypto.a -lz -lpthread \
       -framework CoreFoundation -framework CoreGraphics -framework ImageIO
SRC = src/buf.c src/crypto.c src/conn.c src/tile.c src/host.c src/client.c
OBJ = $(SRC:src/%.c=build/%.o)

all: build/libmirror.a build/test_core build/mirror-cli

build/%.o: src/%.c include/mirror/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/libmirror.a: $(OBJ)
	ar rcs $@ $^

build/test_core: tests/test_core.c build/libmirror.a
	$(CC) $(CFLAGS) $< build/libmirror.a $(LIBS) -o $@

build/mirror-cli: ../tools/mirror-cli.c build/libmirror.a
	$(CC) $(CFLAGS) $< build/libmirror.a $(LIBS) -o $@

test: build/test_core
	./build/test_core

clean:
	rm -rf build
.PHONY: all test clean

# ASan + UBSan build of the library + mutation fuzzer (no libFuzzer in Apple's CLT clang)
SAN = -fsanitize=address,undefined -fno-omit-frame-pointer -O1
build/san/%.o: src/%.c include/mirror/*.h
	@mkdir -p build/san
	$(CC) $(CFLAGS) $(SAN) -c $< -o $@
build/fuzz: tests/fuzz.c $(SRC:src/%.c=build/san/%.o)
	$(CC) $(CFLAGS) $(SAN) $^ $(LIBS) -o $@
build/test_core_san: tests/test_core.c $(SRC:src/%.c=build/san/%.o)
	$(CC) $(CFLAGS) $(SAN) $^ $(LIBS) -o $@
fuzz: build/fuzz build/test_core_san
	./build/test_core_san | tail -1
	./build/fuzz $(or $(SECS),60) | tail -2
.PHONY: fuzz
