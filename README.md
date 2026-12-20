# msys2_bash_mcp

中文版见 [README 中文版](#中文版)。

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

Tool arguments (`msys2_bash`):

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

Background tasks are managed with the `msys2_bash_task` tool
(`action`: `status`, `output`, `wait`, `cancel`, `list`; plus `task_id` and
optional `timeout_ms`).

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

---

## 中文版

这是一个 Windows 上的本地 MCP stdio 服务器，提供 `msys2_bash`（执行命令）和
`msys2_bash_task`（轮询或取消后台任务）。它默认在 MSYS2 bash（UCRT64）中运行命令。
把 `MSYS2_ROOT` 指向 Git for Windows 的安装目录（见
[在 Git Bash 下使用](#在-git-bash-下使用)）时，也预期可以使用 Git Bash。
这让支持 MCP 的 agent 可以继续使用 MSYS2 工具链（`cmake`、`gcc`/`g++`、`ninja`、
`pkg-config` 等），同时也是在 Windows 上运行 bash 脚本（`.sh`）和 POSIX shell 命令的方式。

### 功能

- 非交互登录 shell（`--login -c`），保持工作目录不变，并加固非交互环境
  （`PAGER=cat`、移除 `SSH_ASKPASS` 等）
- 并发工具调用；只有 JSON-RPC 的 stdout 写入需要串行化
- 通过 `notifications/cancelled` 支持取消
- 内置破坏性命令安全门，支持 `justification` 反射确认
- 超时会把较慢的前台命令转成后台任务，而不是杀整棵进程树；
  `msys2_bash_task` 可以轮询、等待或取消它们
- 合并 stdout/stderr 到达顺序并用 `[stderr] ` 标注，解析进度
  （`JCODE_PROGRESS` / `JCODE_CHECKPOINT` 标记及轻量启发式），并返回结构化
  `_meta`（退出码、超时、进度、intent）
- 输出截断（保留头尾）由 `max_output_bytes` 限制

### 构建

需要 MSYS2 UCRT64（CMake 与 C++20 编译器）。`nlohmann/json` 已内置在 `3rd/` 下，
不需要网络访问。

```bash
./scripts/build.sh
```

生成 `build/msys2_bash_mcp.exe` 和测试程序 `build/msys2_bash_mcp_tests.exe`。

运行测试：

```bash
ctest --test-dir build --output-on-failure
```

### 使用

在 MCP 客户端配置中加入该服务器：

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

环境变量：

| 变量 | 默认 | 含义 |
|---|---|---|
| `MSYS2_ROOT` | `E:\msys2\msys64` | MSYS2 安装根目录（使用 `usr\bin\bash.exe`） |
| `MSYSTEM` | `UCRT64` | 传给 bash 的工具链环境 |
| `MSYS2_BASH_CONFIG` | 未设置 | JSON 配置文件路径（见下文）。允许 MSYS2 风格路径，如 `/d/config.json`。 |
| `MSYS2_BASH_DENY_COMMANDS` | 未设置 | 禁止命令模式：JSON 数组（与 `denied_commands` 相同格式）或按行分隔的正则模式 |

### 在 Git Bash 下使用

Git for Windows 在 `C:\Program Files\Git\usr\bin\bash.exe` 带有一个基于 MSYS2 的
bash。把 `MSYS2_ROOT` 指向 Git 安装根目录，并把 `MSYSTEM` 设为 `MINGW64` 即可尝试：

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

服务器会解析 `<MSYS2_ROOT>\usr\bin\bash.exe` 并以 `--login -c` 运行，这与 Git for
Windows 自己的 CI 调用方式一致（参见
[`git-for-windows/git`](https://github.com/git-for-windows/git)）。
本仓库尚未测试该组合；如果 Git Bash 是你要用的主 shell，请先用简单的 `tools/call`
验证。工具名仍然是 `msys2_bash`，默认的 `MSYS2_ROOT`/`MSYSTEM` 仍面向 MSYS2。

### 禁止命令

可以在命令执行前阻止它。模式是 ECMAScript 正则表达式，默认不区分大小写，匹配原始
`command` 字符串。被阻止的调用返回 `isError: true` 和 `Blocked by configuration: ...`
消息，并且不会启动 bash。

通过 MCP 客户端配置中的环境变量：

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

或通过 `MSYS2_BASH_CONFIG` 指向的 JSON 配置文件：

```json
{
  "denied_commands": [
    "rm\\s+-rf\\s+/",
    { "pattern": "shutdown", "message": "shutting down is blocked" },
    { "pattern": "Format-Volume", "case_sensitive": true }
  ]
}
```

顶层 JSON 数组也可以作为 `denied_commands` 列表。无效配置（JSON 错误、正则错误、
文件缺失）会输出到 stderr，服务器以状态 1 退出，而不是带着部分策略运行。
注意这只是尽最大努力的命令行过滤器，不是沙盒：它无法阻止混淆或间接执行。

`msys2_bash` 工具参数：

| 名称 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `command` | string | 必填 | Bash 命令行 |
| `intent` | string | 空 | 执行该命令的简短意图说明 |
| `justification` | string | 空 | 用于释放被安全门暂扣的目录外破坏性命令 |
| `cwd` | string | 服务器 cwd | 工作目录。接受 Windows 路径和 MSYS2 风格路径，如 `/d/mycode` 或 `/cygdrive/d/mycode`（会转换为 `D:\mycode`）。 |
| `timeout_ms` | integer | `600000` | 超时毫秒数；到期会把命令转成后台任务 |
| `max_output_bytes` | integer | `30000` | 输出上限（最多 16 MiB），UTF-8 安全地保留头尾 |
| `run_in_background` | boolean | `false` | 立即返回任务 id |
| `notify` / `wake` | boolean | `true` / `false` | 完成通知 / 会话唤醒 |
| `stall_wake_seconds` | integer | `0` | 后台唤醒调优参数 |

后台任务由 `msys2_bash_task` 工具管理（`action`：`status`、`output`、`wait`、
`cancel`、`list`，外加 `task_id` 和可选的 `timeout_ms`）。

### 内置破坏性命令安全门

即使没有配置，服务器也会对命令做词法分析，并直接禁止灾难性目标（磁盘根目录、
系统路径、用户主目录、凭据存储、设备节点）。针对当前工作目录之外的破坏性操作会被
暂扣，并要求 agent 带上有实质内容的 `justification` 重新发出。非零退出码会作为
`[exit code: N]` 文本和 `_meta` 返回，而不是 MCP 工具级 `isError`。

快速冒烟测试（在 MSYS2 bash 中）：

```bash
echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}' | ./scripts/run.sh
echo '{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}' | ./scripts/run.sh
echo '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"msys2_bash","arguments":{"command":"gcc --version | head -1"}}}' | ./scripts/run.sh
# 后台或提升后的任务可以用 msys2_bash_task 轮询：
echo '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"msys2_bash_task","arguments":{"action":"list"}}}' | ./scripts/run.sh
```

### 风险与免责声明

- `msys2_bash` 以你的用户权限执行任意命令。没有沙盒或权限提示。
- 子进程会继承服务器的完整环境，包括其中的任何秘密或 API 密钥。
- 只连接可信的 MCP 客户端，不要传入可能诱使 agent 执行破坏性命令的不可信提示。
- 本软件按“现状”提供，不作任何保证。你对自己执行的任何命令及其造成的任何损害或
  数据丢失负责。

### 许可

MIT + NO CLAUDE License (MITNC-1.0)。参见 [LICENSE](LICENSE) 和
<https://github.com/the-shop/mitnc>。
