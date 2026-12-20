# msys2_bash_mcp

## What this is

A local MCP stdio server that exposes a single tool called `msys2_bash`.
The tool runs a command inside MSYS2's bash (UCRT64 by default), which is
where the user's C/C++ toolchain lives (cmake, gcc/g++, ninja, pkg-config,
etc.).

**Why we need this:** jcode's built-in `bash` tool on Windows is hardcoded
to invoke `cmd.exe` (see `crates/jcode-app-core/src/tool/bash.rs`). That
cannot be overridden from outside. So instead, we register an additional
tool and instruct the agent to prefer it for compilation tasks.

## Repository layout

```
.
├── AGENTS.md            ← you are here
├── CMakeLists.txt
├── .gitignore
├── 3rd/
│   └── nlohmann/
│       └── json.hpp     ← bundled single-header dependency
├── scripts/
│   ├── build.sh         ← cmake configure + build
│   └── run.sh           ← build if needed, then exec the server
└── src/
    └── main.cpp         ← all implementation
```

## Building

Requires MSYS2 UCRT64. Open **MSYS2 UCRT64 bash** (not cmd.exe) and:

    ./scripts/build.sh

This produces `build/msys2_bash_mcp.exe`.

Build-time dependencies:
- CMake + a C++20 compiler (both come with MSYS2 UCRT64)
- `nlohmann/json` — bundled at `3rd/nlohmann/json.hpp` (no network needed)

## Wiring it into jcode

Add to your jcode MCP config (`~/.jcode/mcp.json` or
`<project>/.jcode/mcp.json` — check your jcode version for the exact
location; the format is the Claude-Code `mcpServers` shape):

```json
{
  "mcpServers": {
    "msys2": {
      "command": "C:\\path\\to\\msys2_bash_mcp.exe",
      "args": [],
      "env": {
        "MSYS2_ROOT": "E:\\msys2\\msys64",
        "MSYSTEM": "UCRT64"
      }
    }
  }
}
```

The only two env vars the server reads:

| Env | Default | Meaning |
|---|---|---|
| `MSYS2_ROOT` | `E:\msys2\msys64` | Where MSYS2 is installed; the server looks for `usr\bin\bash.exe` under it. |
| `MSYSTEM`    | `UCRT64`           | Passed to bash so `/etc/profile` picks the right toolchain PATH. |

### Telling the agent to use it

Just adding the MCP tool isn't enough — the model might still reach for the
built-in `bash` first. Put a line in your project's `AGENTS.md` (or a
system prompt) such as:

> On Windows, use `msys2_bash` (MCP tool) for cmake / gcc / g++ / make /
> ninja / pkg-config and any other MSYS2 toolchain command. Do not use the
> built-in `bash` tool for compilation.

## Tool arguments

| Name | Type | Default | Notes |
|---|---|---|---|
| `command` (required) | string | — | Bash command line. |
| `cwd` | string | server cwd | Often the jcode project root. Leave empty to inherit. |
| `timeout_ms` | integer | `600000` | On expiry the entire process tree is killed. |
| `max_output_bytes` | integer | `4194304` (4 MiB) | Per-stream (stdout / stderr). Head + tail kept, middle elided. |

## Concurrency, cancellation, process tree

- **Multi-session:** each jcode session spawns its own MCP server process
  (stdio transport). Server instances are completely independent — no
  shared state, no locks across sessions.
- **In-session concurrency:** `tools/call` requests run on separate
  `std::thread`s. Only writes to `stdout` take a mutex (so the JSON-RPC
  framing stays intact). Bash invocations run in parallel.
- **Cancellation:** MCP `notifications/cancelled` sets a flag on the
  corresponding active request. The wait loop polls every ~100 ms and, on
  cancel, calls `TerminateJobObject` on the request's Job Object. This
  kills the whole tree (`bash` → `cmake` → `gcc` → `cc1plus`).
- **Timeout:** identical mechanism, just triggered by elapsed time. The
  Job Object exit code is `124` (same convention as GNU `timeout`).

## Why `--login -c` (and not `-i`)?

- `--login` sources `/etc/profile`, which sets `PATH` based on `MSYSTEM`
  (`<msys2_root>\ucrt64\bin` etc.). Without it, `cmake` / `gcc` won't be
  found.
- `-c` runs the command non-interactively and exits — no pty, no prompt,
  no colour codes.
- `CHERE_INVOKING=1` suppresses the `cd "$HOME"` branch inside
  `/etc/profile`, so the working directory is preserved across the shell
  invocation. Without it, `cmake --build .` runs in the wrong directory.

## Why C++ instead of Rust

jcode itself is Rust, but the user's MSYS2 UCRT64 environment has a
C++ toolchain (g++) available by default. Writing the MCP server in C++
means the only build-time requirement is CMake + g++ — no `rustup`, no
`cargo` crates to download. `nlohmann/json` is the only external header
(one bundled header under `3rd/`, no fetch step).

## Known limitations

- **Cannot override jcode's built-in `bash` tool.** This MCP only *adds*
  `msys2_bash`. Guiding the agent to prefer it (see `AGENTS.md` text
  above) is the only lever available today. If jcode later gains a
  "disable built-in bash" flag or a tool-alias mechanism, that can be
  wired up trivially.
- **Truncation is per-stream.** stdout and stderr each get their own
  `max_output_bytes` budget, so the combined response can be up to
  `2 * max_output_bytes`. Reduce `max_output_bytes` if you want a tighter
  cap.
- **Path mapping.** MSYS2 converts many Windows paths automatically, but
  the agent is encouraged to write `/c/...` / `/e/...` style paths to
  avoid surprises.
