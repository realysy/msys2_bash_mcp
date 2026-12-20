#!/usr/bin/env bash
set -euo pipefail

# Run inside MSYS2 UCRT64 bash, from the repo root or anywhere:
#   ./scripts/build.sh

cd "$(dirname "$0")/.."

if ! command -v cmake >/dev/null 2>&1; then
    echo "cmake not found. Run: pacman -S --needed mingw-w64-ucrt-x86_64-cmake" >&2
    exit 1
fi

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-Release}"

cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" -j

echo
echo "Built: $BUILD_DIR/msys2_bash_mcp.exe"
