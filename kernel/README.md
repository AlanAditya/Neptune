# The Neptune kernel

Compiles C++ cells and runs them in one live process. About 1,500 lines of C++20 and POSIX, with no
dependencies.

```bash
cmake -S . -B build && cmake --build build && cmake --install build   # to ~/.neptune/bin
ctest --test-dir build -j 8                                           # tests; need Python 3
```

Running cells needs a compiler named `c++` that supports C++23. Developed on macOS; nothing in it is
specific to macOS, but it hasn't been tried on Linux yet.

## Protocol

One JSON object per line. Requests go to stdin and run in order:

```json
{"id": "1", "language": "cpp", "source": "std::string who = \"world\";"}
{"id": "2", "language": "cpp", "source": "std::cout << \"hello \" << who; who.size()"}
```

Output arrives on stdout as the cell prints it, then exactly one `done` per request:

```json
{"type":"done","id":"1","success":true,"outputs":[],"compileUs":583201,"runUs":4}
{"type":"output","id":"2","stderr":false,"text":"hello world5\n"}
{"type":"done","id":"2","success":true,"outputs":[],"compileUs":601377,"runUs":21}
```

`compileUs` is how long the cell took to compile and load, and `runUs` its own code, in microseconds; a cell
that didn't compile has no `runUs`. A failed cell has `"success":false` and its error in `outputs`. Close stdin to end the kernel; to
interrupt a cell, kill it. Without a `language`, a cell is plain C++ (`cpp`).

## How a cell runs

1. `cell_splitter.h` splits it into declarations, variables, statements and a final expression.
2. `cell_engine.h` writes one source file: every declaration so far, references to the live variables,
   and a function with the cell's own code. It compiles that to a dynamic library.
3. The library is loaded and stays loaded. Nothing is ever replayed.

A worker thread reads requests and compiles. Cells run on the main thread, which keeps drawing their
windows in between. A small cell takes about 0.6 s on an M-series Mac, nearly all of it the compiler and
the system loading the library.

## Cells

- A last line without a `;` shows its value.
- Declaring a variable, function or type again replaces it. A cell that doesn't compile changes nothing.
- `neptune::on_frame(f)` calls `f` on every frame until `neptune::stop_frames()`.
- An object with `is_open()` and `poll()` is a window: the kernel polls it between cells. If it also has
  `bool refresh(bool changed)`, that is called instead, with whether a cell or `on_frame` has just run. It
  returns whether it is still drawing; while it isn't, the kernel calls it less often.

Limits:

- A function can't use references or arrays declared in the same cell, only in earlier ones.
- An overload added in a later cell replaces the function's earlier overloads.
- Nothing in `namespace std`, and no Objective-C classes.
- A crash in a cell ends the kernel, and its variables with it.

## Environments

Any `language` other than `cpp` names a folder in `~/.neptune/environments` (or `$NEPTUNE_ENVIRONMENTS`).
All of its files are optional:

| | |
|---|---|
| `compile.rsp` | compiler arguments, one per line |
| `link.rsp` | linker arguments, one per line |
| `prelude.h` | included before the first cell |

So a cell can use any library that has headers and something to link. Each language has its own variables.
[`environments/matrix`](../environments/matrix) is one.
