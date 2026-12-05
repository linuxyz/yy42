# y0 interpreter. C99, Linux amd64 and Windows win32 (cross compile).

CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -Werror -D_GNU_SOURCE -g -Isrc
LDFLAGS ?= -lm

SRC := src/main.c src/common.c src/intv.c src/lex.c src/parse.c src/type.c src/sema.c src/interp.c
WIN_CC ?= i686-w64-mingw32-gcc

.PHONY: all test san win32 clean selftest

all: yy0

yy0: $(SRC)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

selftest: yy0
	./yy0 --selftest

test: yy0
	./tests/run.sh ./yy0

# gcc provides the sanitizer runtime on this host. `cc` may be clang without it.
san:
	gcc $(CFLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer -o yy0san $(SRC) $(LDFLAGS)
	./tests/run.sh ./yy0san

win32:
	$(WIN_CC) -std=c99 -Wall -Wextra -Werror -O2 -D_GNU_SOURCE -Isrc -o yy0.exe $(SRC) -lm

clean:
	rm -f yy0 yy0san yy0.exe
