# Matrix cells

A GPU matrix library and a renderer for cells, on macOS. Their source isn't in this repository:
`build.sh` builds it from a WorldOf3D checkout into `~/.neptune/environments/matrix`, in about a minute.

```bash
WORLDOF3D=path/to/AdityaIntelligenceProMax MATRIX_SYNC=path/to/matrix-sync ./build.sh
./tests.py ~/.neptune/bin/neptune-kernel
```

Run it again after changing the library, then restart the kernel. `matrix.h` is included already; for
windows, `#include "renderer.h"`.
