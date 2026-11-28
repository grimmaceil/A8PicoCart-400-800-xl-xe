#!/bin/bash
# Builds the A8PicoCart firmware (UF2) with the Pico SDK.
# Usage (Linux/WSL):  ./build.sh            -> build/a8_pico_cart.uf2
# Needs PICO_SDK_PATH (SDK 1.5.1), cmake >= 3.13 and arm-none-eabi-gcc on PATH,
# or the ~/opt layout used by the maintainer's WSL setup. BUILD_DIR picks the
# CMake build directory (default ~/a8picocart-build).
set -eo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
[ -d "$HOME/opt/cmake/bin" ] && export PATH="$HOME/opt/cmake/bin:$PATH"
[ -d "$HOME/opt/arm-gnu/bin" ] && export PATH="$HOME/opt/arm-gnu/bin:$PATH"
export PICO_SDK_PATH="${PICO_SDK_PATH:-$HOME/opt/pico-sdk}"
BUILD="${BUILD_DIR:-$HOME/a8picocart-build}"
rm -f "$BUILD/a8_pico_cart.uf2" "$BUILD/a8_pico_cart.elf"	# never report a stale binary
cmake -S "$HERE/source/Pico VSCode Project/a8_pico_cart" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release > "$BUILD.cmake.log" 2>&1 || { cat "$BUILD.cmake.log"; exit 1; }
if grep -q "CMake Error" "$BUILD.cmake.log"; then cat "$BUILD.cmake.log"; exit 1; fi
cmake --build "$BUILD" -j"$(nproc)" > "$BUILD.build.log" 2>&1 || { grep -E "error|Error" "$BUILD.build.log" | head -40; exit 1; }
grep -E "warning" "$BUILD.build.log" || true
test -f "$BUILD/a8_pico_cart.uf2"
mkdir -p "$HERE/build"
cp "$BUILD/a8_pico_cart.uf2" "$BUILD/a8_pico_cart.elf" "$BUILD/a8_pico_cart.elf.map" "$HERE/build/"
arm-none-eabi-size "$BUILD/a8_pico_cart.elf"
