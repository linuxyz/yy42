# y0 lexer/parser. C99.
#
# Linux amd64 (LP64):
#   make test
#
# Windows win32 (32-bit x86, ILP32), cross-compiled from Linux:
#   sudo apt-get install gcc-mingw-w64-i686
#   make win32
# That produces build/win32/yy0-parse.exe and yy0-test.exe.
# Run yy0-test.exe on a Windows machine (or under wine). The sources do not
# assume pointer width and do not use `long` for 64-bit values.
#
# Native Windows, from a Visual Studio x86 developer prompt (optional):
#   cl /nologo /std:c11 /W3 /I src /Fe:yy0-parse.exe src\main.c src\arena.c src\lexer.c src\parser.c src\dump.c
#   cl /nologo /std:c11 /W3 /I src /Fe:yy0-test.exe tests\test_main.c src\arena.c src\lexer.c src\parser.c src\dump.c

CC      ?= gcc
BUILD   ?= build
EXE     ?=
CFLAGS  ?= -std=c99 -Wall -Wextra -Wpedantic -g -O0
CPPFLAGS += -Isrc

LIB_SRCS = src/arena.c src/lexer.c src/parser.c src/dump.c
LIB_OBJS = $(patsubst src/%.c,$(BUILD)/%.o,$(LIB_SRCS))

.PHONY: all test clean win32

all: $(BUILD)/yy0-parse$(EXE)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c src/yy.h src/arena.h src/ast.h src/lexer.h | $(BUILD)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(BUILD)/yy0-parse$(EXE): $(LIB_OBJS) src/main.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ src/main.c $(LIB_OBJS)

$(BUILD)/yy0-test$(EXE): $(LIB_OBJS) tests/test_main.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ tests/test_main.c $(LIB_OBJS)

test: $(BUILD)/yy0-test$(EXE)
	./$(BUILD)/yy0-test$(EXE)

win32:
	$(MAKE) CC=i686-w64-mingw32-gcc BUILD=build/win32 EXE=.exe \
		build/win32/yy0-parse.exe build/win32/yy0-test.exe

clean:
	rm -rf build
