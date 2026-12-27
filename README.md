# Neptune

A live kernel for C++. Send it cells, like a Jupyter notebook: each one is compiled to native code and
loaded into a running process, so variables, functions, GPU buffers and open windows stay alive between
cells.

![A plot redrawn on every frame, from notebook cells](docs/wave.gif)

```cpp
#include "renderer.h"
auto r = Renderer::init(900, 500, "wave");
auto [g] = r.subplots<GraphViewer>();
matrix x = matrix::arange(0, 200) * 0.05f;
auto wave = g->plot(x, matrix::sin(x));
```

```cpp
float t = 0, speed = 0.05f;
neptune::on_frame([&] { t += speed; wave.update(x, matrix::sin(x + t)); });
```

```cpp
speed = 0.2f;   // the window is still open, and the wave speeds up
```

## Layout

| | |
|---|---|
| [`kernel/`](kernel) | **The kernel.** Plain C++ and POSIX, built with CMake, no dependencies. It knows nothing about any UI. |
| [`environments/`](environments) | What cells can use besides the standard library. [`matrix`](environments/matrix) adds a GPU matrix library and a renderer. |
| [`ui/mac/`](ui/mac) | A Mac notebook app (Xcode project). |
| [`ui/vscode/`](ui/vscode) | A VS Code extension, with autocomplete. |

A UI starts the kernel and exchanges lines of JSON with it, so anything that can start a process can be
one. Both UIs here open the same `.nbcpp` files.

## Start

1. Install the kernel, to `~/.neptune/bin`:

   ```bash
   cmake -S kernel -B build && cmake --build build && cmake --install build
   ```

2. Open `ui/mac/Neptune.xcodeproj` and run it, or see [`ui/vscode`](ui/vscode). They find the kernel and
   start it when you run a cell.
