#!/bin/bash
# Builds the environment of Matrix cells (see kernel/src/cell_engine.h): WorldOf3D's matrix library
# and renderer as one dylib, their metallibs, and a snapshot of the headers they were built from. Run it
# again after editing WorldOf3D, then restart the kernel. Only reads WorldOf3D and matrix-sync.
set -euo pipefail

SOURCE="${WORLDOF3D:-$HOME/Documents/C++XCODE/WorldOf3D/AdityaIntelligenceProMax}"
SYNC="${MATRIX_SYNC:-$HOME/Documents/C++XCODE/matrix-sync}"
ENV="${NEPTUNE_ENVIRONMENTS:-$HOME/.neptune/environments}/matrix"   # must not contain spaces

# Built aside and swapped in at the end, so a failed build leaves the last good one.
NEW="$ENV.new"
SRC="$NEW/src"
rm -rf "$NEW"
mkdir -p "$SRC/Mods" "$SRC/renderer" "$NEW/obj"

# The flat layout of matrix-sync/debug, with its include and GPUManager rewrites.
for f in "$SOURCE"/matrix/*; do [ -f "$f" ] && cp "$f" "$SRC/"; done
cp -R "$SOURCE/matrix/ops" "$SRC/ops"
cp "$SOURCE"/Mods/{GPUManager.h,Utils.h,Utils.mm} "$SRC/Mods/"
python3 "$SYNC/patch-gpumanager.py" "$SRC/Mods/GPUManager.h"
cp "$SOURCE/module.modulemap" "$SRC/"
for f in SOPs Mods/Camera3D.h cpu_rasteriser.hpp renderer; do
    python3 "$SYNC/copy-flat.py" "$SOURCE/$f" "$SRC/$f"
done

# For autocomplete: clangd completes nothing in files that import modules, so this copy #includes instead.
cp -R "$SRC" "$NEW/clangd"
grep -rlE '^@import' "$NEW/clangd" | while read -r f; do
    sed -E -i '' -e 's/^@import (Utils|GPUManager);/#include "Mods\/\1.h"/' -e 's/^@import simd;/#include <simd\/simd.h>/' \
        -e 's/^@import ([A-Za-z]+);/#import <\1\/\1.h>/' "$f"
done

CXX="$(xcrun -f clang++)"
SDK="$(xcrun --show-sdk-path)"
# What a cell is compiled with, one argument per line. The paths are the final ones, after the swap.
flags() {
    printf '%s\n' -x objective-c++ -std=c++23 -fobjc-arc -DNDEBUG -mcpu=native -fno-math-errno -w -isysroot "$SDK" \
        -fmodules -fcxx-modules "-fmodules-cache-path=$ENV/modules" "-fmodule-map-file=$1/src/module.modulemap" \
        "-I$1/src" "-I$1/src/renderer" "-DMATRIX_METALLIB_PATH=\\\"$ENV/default.metallib\\\""
}
flags "$NEW" > "$NEW/build.rsp"
flags "$ENV" > "$NEW/compile.rsp"
echo '#include "matrix.h"' > "$NEW/prelude.h"
printf '%s\n' "-L$ENV" -lmatrix "-Wl,-rpath,$ENV" -framework Metal -framework Foundation -framework MetalKit \
    -framework CoreGraphics -framework QuartzCore > "$NEW/link.rsp"

compile() { "$CXX" "@$NEW/build.rsp" -O3 "${@:3}" -c "$1" -o "$NEW/obj/$2.o"; }
metal_library() {   # out.metallib, sources...
    local out="$1" name; shift
    local air="$NEW/obj/$(basename "$out" .metallib)"
    mkdir -p "$air"
    printf '%s\n' "$@" | xargs -P 4 -I{} sh -c \
        'xcrun -sdk macosx metal -w -c "$1" -I "$2" -o "$3/$(basename "$1" .metal).air"' _ {} "$SOURCE/ComputeShaders" "$air"
    xcrun -sdk macosx metallib "$air"/*.air -o "$out"
}

shopt -s nullglob
kernels=()
for f in "$SOURCE"/ComputeShaders/*.metal "$SOURCE/AI/FoveatedGrid.metal"; do
    [[ "$f" == *" "[0-9].metal ]] || kernels+=("$f")   # iCloud's "Name 2.metal" copies
done

jobs=()
compile "$SRC/Matrix.mm" matrix & jobs+=($!)
compile "$SRC/Mods/Utils.mm" utils & jobs+=($!)
compile "$SRC/renderer/renderer.mm" renderer "-DRENDER_METALLIB_PATH=\"$ENV/render.metallib\"" & jobs+=($!)
metal_library "$NEW/default.metallib" "${kernels[@]}" & jobs+=($!)
metal_library "$NEW/render.metallib" "$SOURCE/Shaders.metal" "$SOURCE/DAGShaders.metal" & jobs+=($!)
for job in "${jobs[@]}"; do wait "$job"; done

"$CXX" -dynamiclib -isysroot "$SDK" -install_name @rpath/libmatrix.dylib "$NEW"/obj/*.o -o "$NEW/libmatrix.dylib" \
    -framework Metal -framework Foundation -framework CoreGraphics -framework ImageIO -framework Accelerate \
    -framework Cocoa -framework MetalKit -framework QuartzCore -framework ModelIO -framework CoreText

rm -rf "$NEW/obj" "$NEW/build.rsp" "$ENV"
mv "$NEW" "$ENV"
echo "Built $ENV"
