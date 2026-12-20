# msys2_bash_mcp 中文版

英文版见 [README.md](README.md)。

这是一个 Windows 上的本地 MCP stdio 服务器，提供 `msys2_bash`（执行命令）和
`msys2_bash_task`（轮询或取消后台任务）。它默认在 MSYS2 bash（UCRT64）中运行命令。
把 `MSYS2_ROOT` 指向 Git for Windows 的安装目录（见
[在 Git Bash 下使用](#在-git-bash-下使用)）时，也预期可以使用 Git Bash。
这让支持 MCP 的 agent 可以继续使用 MSYS2 工具链（`cmake`、`gcc`/`g++`、`ninja`、
`pkg-config` 等），同时也是在 Windows 上运行 bash 脚本（`.sh`）和 POSIX shell 命令的方式。

## 功能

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

## 构建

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

## 发布版

预编译的 `msys2_bash_mcp.exe` 会附在
[releases](https://github.com/realysy/msys2_bash_mcp/releases)。

这个 exe 不是自包含的。它动态链接 UCRT64 运行时 DLL，并启动
`<MSYS2_ROOT>\usr\bin\bash.exe`。下载发布版后运行需要已安装的 MSYS2 UCRT64
（或基于 MSYS2 的 Git for Windows bash），需要 UCRT64 运行时 DLL 目录在 `PATH` 中，
并且 `MSYS2_ROOT` 指向该安装目录。没有 MSYS2 的干净 Windows 机器无法启动它。

## 使用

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

### `msys2_bash` 工具参数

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

### `msys2_bash_task` 工具参数

`msys2_bash_task` 管理后台任务，包括因超时由前台提升的命令。

| 名称 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `action` | string | `status` | `status`、`output`、`wait`、`cancel`、`list` 之一 |
| `task_id` | string | `list` 外必填 | 要查看或操作的任务 id |
| `timeout_ms` | integer | `600000` | `wait` 的等待上限（毫秒） |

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

## 风险与免责声明

- `msys2_bash` 以你的用户权限执行任意命令。没有沙盒或权限提示。
- 子进程会继承服务器的完整环境，包括其中的任何秘密或 API 密钥。
- 只连接可信的 MCP 客户端，不要传入可能诱使 agent 执行破坏性命令的不可信提示。
- 本软件按“现状”提供，不作任何保证。你对自己执行的任何命令及其造成的任何损害或
  数据丢失负责。

## 许可

MIT + NO CLAUDE License (MITNC-1.0)。参见 [LICENSE](LICENSE) 和
<https://github.com/the-shop/mitnc>。
