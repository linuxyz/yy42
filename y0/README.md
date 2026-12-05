# y0 interpreter

This directory is a C99 interpreter for the y0 language described in `NFR-Y0.md`, plus the v0.0.1 system module `sys/io` from `NFR-Y1.md`. It is a fresh implementation, not a continuation of the older parser branch.

The host targets for v0.0.1 are Linux amd64 and Windows win32. This tree builds and tests on Linux amd64. `make win32` cross-compiles a 32-bit Windows executable; running that binary needs a Windows machine or Wine.

## Build and run

From the repository root:

```sh
make -C y0
make -C y0 test
make -C y0 san          # AddressSanitizer and UndefinedBehaviorSanitizer
make -C y0 win32        # requires i686-w64-mingw32-gcc
./y0/yy0 path/to/file.yy arg1 arg2
./y0/yy0 --selftest     # integer arithmetic self-check
```

A compile error or a runtime error stops the program. Runtime errors exit with status 1. Compile errors also exit with status 1 and do not run the program. A program that finishes the entry file exits with status 0.

`./y0/yy0 file.yy a b` sets `$0` to the absolute path of `file.yy`, `$1` to `a`, `$2` to `b`, and `$#` to 2. `$*` is a compile error.

## What is implemented

Enough of y0 to run straightforward scripts:

- scalars `bool`, `char`, `str`, `i8`–`i256`, `u8`–`u256`, `f32`, `f64`, with checked arithmetic (no C signed overflow)
- variables, `const`, assignment including compound assignment and multi-value swap
- operators, `if` / `else`, `while`, C-style `for`, `for-in`, `switch` on integers, `char`, and `bool`
- functions: definition before use, self-recursion, no nested functions, no mutual recursion
- inferred or written return types, multiple `return` values when the call is the whole right-hand side or a discarded statement
- arrays `T[]` and `T[N]`, `append` / `pop`, `i32` indexes, negative indexes
- rectangular arrays `T[N, M]`, partial indexes, `.len`, `m[].len` / `m[,].len`
- `T[,]` only as a parameter; a fixed rectangle of the same rank can be passed to it
- composite parameters bind by reference; a call-site `*` copies and then binds; assigning through the parameter writes through
- `struct` values, `class` references, `new`, methods, `this`, `nil`, one destructor per class
- field-chain compatibility for a call, an assignment, or a comparison when one value can reach the other type along visible fields
- `import`, including `import sys/io`, and `using`
- `sizeof` for the types the spec allows
- script arguments `$n` and `$#` (no `$*`)
- `sys/io`: `in`, `out(str)`, `out(i32)`, `err(str)`, `err(i32)`
- explicit `str` to `u8[]` and `u8[]` to `str` (UTF-8)

Algorithm examples live in `examples-y0/` and are part of `make -C y0 test`.

Integer results that do not fit, division by zero, out-of-range indexes, `pop` of an empty array, and use of a `nil` class stop with a runtime error.

## Temporary implementation choices

These are not language rules. They are isolated so the interpreter can run while the spec still says the point is unspecified.

- **System library root.** The spec does not yet say where the system library lives or how a file is recognized as a system module. The interpreter looks for a root directory in this order: `$YY42_SYSLIB` if set, otherwise the first of the executable's directory, its parent, and the current directory that contains `sys/io.yy`. A module path such as `sys/io` is that root plus `sys/io.yy`. A file loaded from that root is treated as a system module, so its `extern` block is implemented by the interpreter. `import ./...` and `import ../...` never take that path. An `extern` in any other module is rejected, because C ABI linking is outside this y0 milestone.
- **`io.in` at EOF.** The spec does not say what `in()` returns at end of file. This interpreter returns `""`.
- **Host text encoding.** `str` values are UTF-16 internally, as specified. `out` / `err` write UTF-8, and `in` reads UTF-8. That is the host I/O encoding used here, not a language rule.
- **Collection timing.** Unreachable class objects are collected at statement boundaries. Destructors in one batch run in reverse allocation order; after each destructor, references to that object become `nil`; field storage is released after the batch's destructors. Objects still reachable from globals are not destroyed when the process exits. The moment of collection for a class with no destructor is not something a program can observe.
- **Limits.** Array rank is at most 8. Call depth is at most 4096; going past that is a runtime error (the host stack limit the spec leaves to the implementation). Identifiers are ASCII. Deep class equality stops at a nesting depth of 64 and treats that pair as equal, which is coarser than the spec's "same pair already being compared" rule.

## Not in this tree

- C ABI `extern`, `tie`, `cstr`, and anonymous `class` (y1 beyond `sys/io`)
- rectangular-array literals, and any way to build a free-standing unsized rectangle (`T[,]`, `T[,,]`). The spec leaves both unspecified, so they are not invented here
- a source spelling for the type of `m[i]` on a `T[,]` parameter. Indexing still works; the result is a fixed-shape array reference whose length is known only at run time
- y2 and y4

Empty-character conversions that the spec marks as not yet specified do not produce a value. If one is evaluated, the program stops.

## Continuous integration and releases

`.github/workflows/ci.yml` runs on every push and on every pull request. It builds the interpreter on Linux amd64, then runs `make -C y0 test` and `make -C y0 san`.

`.github/workflows/release.yml` runs when a tag matching `v*` is pushed, and when a GitHub Release is published. It builds Linux amd64 `yy0` and Windows win32 `yy0.exe`, then uploads those two files as assets of the GitHub Release for that tag.

To publish a version:

```sh
git tag v0.0.1
git push origin v0.0.1
```

If the tag has no release yet, the workflow creates one and attaches `yy0` and `yy0.exe`. Publishing a release from an existing `v*` tag runs the same build and uploads the same two assets.
