#!/usr/bin/env bash
set -euo pipefail

# Build if needed, then exec the MCP server (stdio). Useful for manual testing:
#
#   echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}' | ./scripts/run.sh

cd "$(dirname "$0")/.."

BIN="build/msys2_bash_mcp.exe"
if [ ! -x "$BIN" ]; then
    ./scripts/build.sh
fi

exec "./$BIN" "$@"
