# msys2_bash_mcp

中文版见 [README 中文版](README.zh-CN.md)。

A local MCP stdio server for Windows that exposes `msys2_bash` (run a command)
and `msys2_bash_task` (poll/cancel background tasks).
It runs commands inside MSYS2 bash (UCRT64 by default). Git Bash is also
expected to work when pointed at its installation directory (see
[Using with Git Bash](#using-with-git-bash)). This keeps the MSYS2 toolchain
(`cmake`, `gcc`/`g++`, `ninja`, `pkg-config`, ...) usable by MCP-capable agents,
and it is also the way to run bash shell scripts (`.sh`) and POSIX shell commands
on Windows.

## Features

- Non-interactive login shell (`--login -c`), preserving the working directory,
  with non-interactive env hardening (`PAGER=cat`, no `SSH_ASKPASS`, etc.)
- Concurrent tool calls; only JSON-RPC stdout writes are serialized
- Cancellation via `notifications/cancelled`
- Built-in destructive-command safety gate with `justification` reflection
- Timeout promotes slow foreground commands to background tasks instead of
  killing the process tree; `msys2_bash_task` polls, waits, or cancels them
- Merged stdout/stderr ordering with `[stderr] ` labels, progress parsing
  (`JCODE_PROGRESS` / `JCODE_CHECKPOINT` markers and light heuristics), and
  structured `_meta` (exit code, time-out, progress, intent)
- Output truncation (head + tail) bounded by `max_output_bytes`

## Build

Requires MSYS2 UCRT64 (CMake + a C++20 compiler). `nlohmann/json` is bundled
under `3rd/`, so no network access is needed.

```bash
./scripts/build.sh
```

Produces `build/msys2_bash_mcp.exe` and the test binary
`build/msys2_bash_mcp_tests.exe`.

Run tests:

```bash
ctest --test-dir build --output-on-failure
```

## Release

Prebuilt `msys2_bash_mcp.exe` assets are attached to
[releases](https://github.com/realysy/msys2_bash_mcp/releases).

The executable is not self-contained. It dynamically links UCRT64 runtime DLLs
and spawns `<MSYS2_ROOT>\usr\bin\bash.exe`. To run a downloaded release you
need MSYS2 UCRT64 installed (or the MSYS2-based Git for Windows bash), the UCRT64
runtime DLL directory on `PATH`, and `MSYS2_ROOT` pointing to that installation.
It will not start on a clean Windows machine without MSYS2.

## Use

Add the server to your MCP client configuration:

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

Environment variables:

| Variable | Default | Meaning |
|---|---|---|
| `MSYS2_ROOT` | `E:\msys2\msys64` | MSYS2 installation root (uses `usr\bin\bash.exe`) |
| `MSYSTEM` | `UCRT64` | Toolchain environment passed to bash |
| `MSYS2_BASH_CONFIG` | unset | Path to a JSON config file (see below). MSYS2-style paths such as `/d/config.json` are accepted. |
| `MSYS2_BASH_DENY_COMMANDS` | unset | Denied command patterns: a JSON array (same entries as `denied_commands`) or newline-separated regex patterns |

### Using with Git Bash

Git for Windows ships an MSYS2-based bash at
`C:\Program Files\Git\usr\bin\bash.exe`, so the server can use it by pointing
`MSYS2_ROOT` at the Git installation root and setting `MSYSTEM` to `MINGW64`:

```json
{
  "mcpServers": {
    "msys2": {
      "command": "C:\\path\\to\\msys2_bash_mcp.exe",
      "args": [],
      "env": {
        "MSYS2_ROOT": "C:\\Program Files\\Git",
        "MSYSTEM": "MINGW64"
      }
    }
  }
}
```

The server resolves `<MSYS2_ROOT>\usr\bin\bash.exe` and runs it with
`--login -c`, which matches how Git for Windows' own CI invokes
`C:/Program Files/Git/usr/bin/bash.exe` in
[`git-for-windows/git`](https://github.com/git-for-windows/git).
This combination has not been tested in this repository yet; if Git Bash is
your primary shell, verify a simple `tools/call` before relying on it. The tool
is still named `msys2_bash` and its default `MSYS2_ROOT`/`MSYSTEM` remain
MSYS2-oriented.

### Forbidden commands

You can block commands before they are executed. Patterns are ECMAScript
regular expressions matched (case-insensitive by default) against the raw
`command` string. A blocked call returns `isError: true` with a
`Blocked by configuration: ...` message and never spawns bash.

Via env in the MCP client config:

```json
{
  "mcpServers": {
    "msys2": {
      "command": "C:\\path\\to\\msys2_bash_mcp.exe",
      "env": {
        "MSYS2_ROOT": "E:\\msys2\\msys64",
        "MSYS2_BASH_DENY_COMMANDS": "[\"rm\\\\s+-rf\\\\s+/\", \"shutdown\"]"
      }
    }
  }
}
```

Or via a JSON config file referenced by `MSYS2_BASH_CONFIG`:

```json
{
  "denied_commands": [
    "rm\\s+-rf\\s+/",
    { "pattern": "shutdown", "message": "shutting down is blocked" },
    { "pattern": "Format-Volume", "case_sensitive": true }
  ]
}
```

A top-level JSON array is also accepted as the `denied_commands` list. Invalid
config (bad JSON, invalid regex, missing file) is reported on stderr and the
server exits with status 1 rather than running with a partially loaded policy.
Note that this is a best-effort command-line filter, not a sandbox: it cannot
prevent obfuscated or indirect execution.

### `msys2_bash` tool arguments

| Name | Type | Default | Notes |
|---|---|---|---|
| `command` | string | required | Bash command line |
| `intent` | string | empty | Short description of why the command runs |
| `justification` | string | empty | Releases a gate-held out-of-tree destructive command |
| `cwd` | string | server cwd | Working directory. Accepts Windows paths and MSYS2-style paths such as `/d/mycode` or `/cygdrive/d/mycode` (translated to `D:\mycode`). |
| `timeout_ms` | integer | `600000` | Timeout in milliseconds; promotes to a background task on expiry |
| `max_output_bytes` | integer | `30000` | Output cap (clamped to 16 MiB), UTF-8 safe head + tail |
| `run_in_background` | boolean | `false` | Return a task id immediately |
| `notify` / `wake` | boolean | `true` / `false` | Completion notification / session wake |
| `stall_wake_seconds` | integer | `0` | Background wake tuning |

### `msys2_bash_task` tool arguments

`msys2_bash_task` manages background tasks, including commands promoted
from the foreground on timeout.

| Name | Type | Default | Notes |
|---|---|---|---|
| `action` | string | `status` | One of `status`, `output`, `wait`, `cancel`, `list` |
| `task_id` | string | required except for `list` | Task to inspect or manage |
| `timeout_ms` | integer | `600000` | Wait limit for `wait` |

### Built-in destructive-command gate

Even with no config, the server tokenizes commands and blocks catastrofic
targets (drive roots, system paths, home directories, credential stores, device
nodes) outright. Destructive operations outside the current working directory
are held and ask the agent to re-issue with a substantive `justification`.
Non-zero exit codes are reported as `[exit code: N]` text and in `_meta`
rather than as an MCP `isError`.

Quick smoke test (in MSYS2 bash):

```bash
echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}' | ./scripts/run.sh
echo '{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}' | ./scripts/run.sh
echo '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"msys2_bash","arguments":{"command":"gcc --version | head -1"}}}' | ./scripts/run.sh
# Background / promoted tasks can be polled with msys2_bash_task:
echo '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"msys2_bash_task","arguments":{"action":"list"}}}' | ./scripts/run.sh
```

## Risks and Disclaimer

- `msys2_bash` executes arbitrary commands with your user privileges. There is
  no sandbox or permission prompt.
- Child processes inherit the server's full environment, including any secrets
  or API keys present there.
- Only connect trusted MCP clients and never pass untrusted prompts that can
  instruct an agent to run destructive commands.
- This software is provided "as is", without warranty of any kind. You are
  responsible for any command it executes and any resulting damage or data loss.

## License

MIT + NO CLAUDE License (MITNC-1.0). See [LICENSE](LICENSE) and
<https://github.com/the-shop/mitnc>.
