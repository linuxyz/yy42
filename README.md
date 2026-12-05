# YY42
YY42 is Yet Your final answer

The y0 language is specified in `NFR-Y0.md`. This tree also contains a C99 lexer and parser for that language (`src/`). It builds an AST. It does not interpret programs and it does not execute `sys/io`.

```sh
make test          # Linux amd64
make               # build/yy0-parse
```

Windows win32 (32-bit x86, ILP32) can be cross-compiled from Linux:

```sh
sudo apt-get install gcc-mingw-w64-i686
make win32         # build/win32/yy0-parse.exe and yy0-test.exe
```

Run `yy0-test.exe` on Windows. A Visual Studio x86 command line is noted in the Makefile. The sources use `stdint.h` fixed-width types and do not treat `long` as 64-bit, so the same files are valid for ILP32 and LP64.

What the parser covers, and what it leaves for later, is described at the top of `src/parser.c`.
