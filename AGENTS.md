# msys2_bash_mcp

## What this is

A local MCP stdio server that exposes a single tool called `msys2_bash`.
The tool runs a command inside MSYS2's bash (UCRT64 by default), which is
where the C/C++ toolchain lives (cmake, gcc/g++, ninja, pkg-config, etc.).
It can also be pointed at Git for Windows' bash by setting
`MSYS2_ROOT=C:\Program Files\Git` and `MSYSTEM=MINGW64` (the server finds
`usr\bin\bash.exe` under the root; not yet tested in this repo).

## Repository layout

```
.
├── README.md
├── LICENSE
├── AGENTS.md            ← you are here
├── CMakeLists.txt
├── .gitignore
├── 3rd/
│   └── nlohmann/
│       └── json.hpp     ← bundled single-header dependency
├── scripts/
│   ├── build.sh         ← cmake configure + build
│   └── run.sh           ← build if needed, then exec the server
├── tests/
│   ├── CMakeLists.txt
│   ├── test_framework.h ← minimal test registry + assertions
│   ├── test_main.cpp    ← runner
│   └── cases/           ← test cases split by category
└── src/
    ├── main.cpp         ← entry point: includes the modules + main()
    ├── common.h         ← shared platform and std-library includes
    ├── utf8.h           ← UTF-8/UTF-16 conversion + command-line escaping
    ├── env_block.h      ← child environment block construction
    ├── output_buffer.h  ← head/tail output truncation + pipe reader
    ├── config.h         ← path mapping + denied-command configuration
    ├── run_command.h    ← bash process launch + Job Object lifecycle
    └── jsonrpc.h        ← JSON-RPC schema, dispatch, cancellation
```

## Building

Requires MSYS2 UCRT64. Open **MSYS2 UCRT64 bash** (not cmd.exe) and:

    ./scripts/build.sh

This produces `build/msys2_bash_mcp.exe` and
`build/msys2_bash_mcp_tests.exe`.

Build-time dependencies:
- CMake + a C++20 compiler (both come with MSYS2 UCRT64)
- `nlohmann/json` — bundled at `3rd/nlohmann/json.hpp` (no network needed)

Run tests:

    ctest --test-dir build --output-on-failure

## Wiring it into an MCP client

Add the server to your MCP client config (Claude-Code `mcpServers` shape):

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

The server reads these env vars:

| Env | Default | Meaning |
|---|---|---|
| `MSYS2_ROOT` | `E:\msys2\msys64` | Where MSYS2 is installed; the server looks for `usr\bin\bash.exe` under it. |
| `MSYSTEM`    | `UCRT64`           | Passed to bash so `/etc/profile` picks the right toolchain PATH. |
| `MSYS2_BASH_CONFIG` | unset | Path to a JSON config file with `{"denied_commands": [...]}` (top-level array also accepted). MSYS2-style paths allowed. |
| `MSYS2_BASH_DENY_COMMANDS` | unset | JSON array of entries or newline-separated regex patterns for forbidden commands. |

### Denied commands

Entries are ECMAScript regexes searched against the raw `command` string
(case-insensitive by default). Each entry is either a string pattern or an
object `{"pattern": "...", "message": "...", "case_sensitive": true}`.
Matching commands are rejected before bash is spawned, returning a tool error
`Blocked by configuration: ...`. Config is loaded once at startup; load or
parse errors are printed to stderr and the server exits 1 (fail closed).
This is a best-effort filter, not a sandbox.

### Telling an agent to use it

Adding the MCP tool alone may not be enough — an agent might still reach for
another shell tool first. Add a line such as the following to your project
instructions or system prompt:

> On Windows, use `msys2_bash` (MCP tool) for cmake / gcc / g++ / make /
> ninja / pkg-config and any other MSYS2 toolchain command instead of any
> other shell tool. Also use it whenever you need to run a bash shell
> script (`.sh`) or any other POSIX shell command.

## Tool arguments

| Name | Type | Default | Notes |
|---|---|---|---|
| `command` (required) | string | — | Bash command line. |
| `cwd` | string | server cwd | Working directory. Leave empty to inherit. Windows paths and MSYS2-style paths (`/d/mycode`, `/cygdrive/d/mycode`) are both accepted; MSYS2 paths are translated before spawning. |
| `timeout_ms` | integer | `600000` | On expiry the entire process tree is killed. |
| `max_output_bytes` | integer | `4194304` (4 MiB) | Per-stream (stdout / stderr), clamped to 64 MiB. Head + tail kept, middle elided. |

## Concurrency, cancellation, process tree

- **Multi-session:** each MCP session spawns its own server process (stdio
  transport). Server instances are completely independent.
- **In-session concurrency:** `tools/call` requests run on separate
  `std::thread`s. Only writes to `stdout` take a mutex (so the JSON-RPC
  framing stays intact). Bash invocations run in parallel.
- **Handle inheritance:** each child inherits only the current request's
  stdout/stderr/NUL handles via `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`.
- **Cancellation:** MCP `notifications/cancelled` sets a flag on the
  corresponding active request. The wait loop polls every ~100 ms and, on
  cancel, calls `TerminateJobObject` on the request's Job Object. This
  kills the whole tree (`bash` → `cmake` → `gcc` → `cc1plus`).
- **Timeout:** identical mechanism, just triggered by elapsed time. The
  Job Object exit code is `124` (same convention as GNU `timeout`).
- **Shutdown:** on stdin EOF the server waits for in-flight `tools/call`
  requests to finish before exiting.

## Why `--login -c` (and not `-i`)?

- `--login` sources `/etc/profile`, which sets `PATH` based on `MSYSTEM`
  (`<msys2_root>\ucrt64\bin` etc.). Without it, `cmake` / `gcc` won't be
  found.
- `-c` runs the command non-interactively and exits — no pty, no prompt,
  no colour codes.
- `CHERE_INVOKING=1` suppresses the `cd "$HOME"` branch inside
  `/etc/profile`, so the working directory is preserved across the shell
  invocation. Without it, `cmake --build .` runs in the wrong directory.

## Security notes

- The tool executes arbitrary commands with the user's privileges; there is
  no sandbox.
- Child processes inherit the server's full environment, including any
  secrets present in it.
- Only connect trusted MCP clients.

## Known limitations

- **Truncation is per-stream.** stdout and stderr each get their own
  `max_output_bytes` budget, so the combined response can be up to
  `2 * max_output_bytes`. Reduce `max_output_bytes` if you want a tighter
  cap.
- **Path mapping.** MSYS2 converts many Windows paths automatically, but
  prefer `/c/...` / `/e/...` style paths to avoid surprises.
