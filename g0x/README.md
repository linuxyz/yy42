# g0x

`y1-g0x` runs Y0/Y1 programs using TinyCC. It reuses the g0 lexer, parser, semantic checker, module loader and C11 emitter. `libtcc` compiles each generated C module and the generated entry point. The driver can relocate the result in memory, link a native executable, or build a binary module.

## Build

Build the g0 SDK with `python tools/build_c11.py`. Build TinyCC from source using its platform instructions. The driver uses the one-argument `tcc_relocate` API from the TinyCC `mob` source. The TinyCC revision used for validation is `79ba990875c3c316f8cd06672896063e38f40887`.

On Windows, run TinyCC's `win32/build-tcc.bat` from its `win32` directory and pass that directory to `--tinycc`.

```powershell
python tools/build_g0x.py --tinycc path/to/tinycc/win32
python tools/test_g0x.py
```

On Linux, install TinyCC into a local prefix with `./configure --prefix=…`, `make`, and `make install`. Pass that prefix to `--tinycc`.

```sh
python3 tools/build_g0x.py --tinycc /path/to/tinycc-prefix
python3 tools/test_g0x.py
```

Both scripts accept `--help`. The build defaults to `build/g0x` and uses the C compiler recorded by the g0 SDK. [TinyCC source](https://github.com/TinyCC/tinycc/tree/79ba990875c3c316f8cd06672896063e38f40887)

## Run

```powershell
build/g0x/y1-g0x.exe examples/language/array_views.y1
build/g0x/y1-g0x.exe --native -o build/array-views.exe examples/language/array_views.y1
build/array-views.exe
```

Use the same commands without `.exe` on Linux. Arguments after the entry path in script mode go to the Y1 program. The native executable uses the g0x support library copied beside it. Keep the library and any copied FFI dependencies with the executable. Relative libraries configured in `libraries.conf` require native mode.

The typed C path supports calls across modules with rank-one fixed arrays, dynamic arrays and views. Elements use native scalar storage, plain `struct` layouts, or references to the supported classes without destructors. A view observes changes to the source array's length. Typed `str` values use pointers to length-prefixed UTF-16 data, with UTF-8 conversion at the runtime I/O boundary.

Nested arrays, arrays carrying types with unsupported lifetime behavior, and 128/256-bit integer element lowering use the managed AOT path. The g0 executable provides the persistent REPL.

## Build a binary module

```powershell
y1-g0x.exe --shared --module ext/sample -o y1_sample.dll sample.y1
```

```sh
./y1-g0x --shared --module ext/sample -o liby1_sample.so sample.y1
```

Keep the copied support library and FFI dependencies alongside the module. A native host loads the module and calls `y1_plugin_query` from the ABI in [y1_plugin.h](../g0/include/y1_plugin.h). Querying the descriptor is independent of initialization. Initialize a state before invoking a function, serialize callbacks into the library, and clean up after using the state.

The descriptor exposes the entry module's public functions by name and normalized overload signature. ABI v1 supports scalars, contiguous fixed arrays and array views as arguments, and state-owned handles for named Y1 records. A writable array must be supplied for a mutable array argument. The type table includes records reachable from exported function signatures and their public declarations. For a struct with a Y1 `sizeof` layout, the table also gives field offsets, size, alignment, and anonymous slots for private fields. Class objects and managed struct values stay inside the module. Hosts pass their handles back to the same state and release handles through the module callback.
