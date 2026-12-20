#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."

BIN="build/tests/msys2_bash_mcp_tests.exe"
if [ ! -x "$BIN" ]; then
    ./scripts/build.sh
fi

ctest --test-dir build --output-on-failure
