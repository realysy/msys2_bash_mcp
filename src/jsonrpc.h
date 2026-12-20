// msys2_bash_mcp - MCP stdio JSON-RPC plumbing: schema, dispatch, cancellation
// and background-task management.

#pragma once

#ifndef MSYS2_BASH_MCP_JSONRPC_H
#define MSYS2_BASH_MCP_JSONRPC_H

#include "common.h"
#include "config.h"
#include "run_command.h"

// ===================== MCP server plumbing =====================

static std::mutex g_stdoutMutex;

static void sendJson(const json& j) {
    std::string s = j.dump(-1, ' ', false, json::error_handler_t::replace);
    s.push_back('\n');
    std::lock_guard<std::mutex> lk(g_stdoutMutex);
    fwrite(s.data(), 1, s.size(), stdout);
    fflush(stdout);
}

static json makeError(const json& id, int code, const std::string& msg) {
    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", msg}}}
    };
}

static json makeResult(const json& id, const json& result) {
    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result}
    };
}

// ---- Active request registry for cancellation ----

struct ActiveRequest {
    std::atomic<bool> cancelled{false};
};

static std::mutex g_activeMutex;
static std::unordered_map<std::string, std::shared_ptr<ActiveRequest>> g_active;

// In-flight tools/call requests: main waits for these before exiting on EOF.
static int g_inflight = 0;
static std::mutex g_inflightMtx;
static std::condition_variable g_inflightCv;

static std::string stringifyId(const json& id) {
    if (id.is_string()) return id.get<std::string>();
    return id.dump();
}

// ---- Tool schemas ----

static json buildToolSchema() {
    return json{
        {"name", "msys2_bash"},
        {"description",
         "Execute a command inside MSYS2 bash (UCRT64 by default). "
         "Use this - NOT the built-in bash tool - whenever you need to run "
         "cmake, gcc/g++, make, ninja, pkg-config, or any other tool that lives "
         "in the MSYS2 environment. Also use this whenever you need to run a "
         "bash shell script (.sh), for example `bash script.sh`, or any other "
         "POSIX shell script/command; shell scripts execute inside MSYS2 bash. "
         "Paths can use MSYS2 conventions (/c/..., /e/...). "
         "The shell is a non-interactive login shell: /etc/profile is sourced, "
         "PATH is set according to MSYSTEM, and the working directory is preserved. "
         "Supports cancellation via notifications/cancelled, destructive-command "
         "safety gating, progress parsing, background tasks, and truncates output "
         "(head + tail) to max_output_bytes to keep responses bounded."},
        {"inputSchema", {
            {"type", "object"},
            {"properties", {
                {"command", {
                    {"type", "string"},
                    {"description", "Bash command line to execute."}
                }},
                {"intent", {
                    {"type", "string"},
                    {"description", "A short description of why you are running this command."}
                }},
                {"justification", {
                    {"type", "string"},
                    {"description", "A substantive explanation required when the safety gate "
                                    "holds a destructive command that targets a path outside "
                                    "the working directory. Catastrophic targets stay blocked."}
                }},
                {"cwd", {
                    {"type", "string"},
                    {"description", "Working directory. Defaults to the MCP server's cwd, "
                                    "which is usually the jcode project root."}
                }},
                {"timeout_ms", {
                    {"type", "integer"},
                    {"description", "Timeout in milliseconds. Default 600000 (10 min). "
                                    "The unit is milliseconds. On expiry the command is "
                                    "promoted to a background task."}
                }},
                {"max_output_bytes", {
                    {"type", "integer"},
                    {"description", "Maximum output bytes per stream (stdout, stderr). "
                                    "Default 30000. Head and tail are kept; the middle is "
                                    "elided with a marker."}
                }},
                {"run_in_background", {
                    {"type", "boolean"},
                    {"description", "Start the command as a background task and return immediately "
                                    "with a task id. Poll with the msys2_bash_task tool."}
                }},
                {"notify", {
                    {"type", "boolean"},
                    {"description", "When run_in_background is true, send a notification on "
                                    "completion. Default true."}
                }},
                {"wake", {
                    {"type", "boolean"},
                    {"description", "When run_in_background is true, wake the session on completion. "
                                    "Default false."}
                }},
                {"stall_wake_seconds", {
                    {"type", "integer"},
                    {"description", "When run_in_background is true, also wake after this many "
                                    "seconds without output. Minimum 30."}
                }},
            }},
            {"required", json::array({"command"})}
        }}
    };
}

static json buildTaskToolSchema() {
    return json{
        {"name", "msys2_bash_task"},
        {"description",
         "Manage background tasks started by msys2_bash (run_in_background=true "
         "or promoted by a time out). Actions: status, output, wait, cancel, list."},
        {"inputSchema", {
            {"type", "object"},
            {"properties", {
                {"action", {
                    {"type", "string"},
                    {"description", "status | output | wait | cancel | list. Default status."}
                }},
                {"task_id", {
                    {"type", "string"},
                    {"description", "Background task id, e.g. msys2-bash-1."}
                }},
                {"timeout_ms", {
                    {"type", "integer"},
                    {"description", "For action=wait: maximum wait in milliseconds. Default 600000."}
                }},
            }},
            {"required", json::array({"action"})}
        }}
    };
}

// The MCP client registry prefixes tools as "mcp__<server>__<tool>", so
// accept both the raw tool name and the prefixed form to be forgiving of how
// an agent addresses the tool.
static bool isToolName(const std::string& name) {
    return name == "msys2_bash" ||
           name == "mcp__msys2__msys2_bash";
}

static bool isTaskToolName(const std::string& name) {
    return name == "msys2_bash_task" ||
           name == "mcp__msys2__msys2_bash_task";
}

// ---- Background tasks ----

struct BakgroundTask {
    std::string id;
    std::string command;
    std::string cwd;
    std::string intents;
    std::string justification;
    int timeotMs = 0;
    int internalTimeotMs = 0;
    size_t maxOutputBytes = 0;
    bool notify = true;
    bool wake = false;
    int stallWakeSeconds = 0;
    bool running = true;
    bool done = false;
    std::atomic<bool> cancelled{false};
    std::mutex mtx;
    RunResult result;
};

static std::mutex g_tasksMutex;
static std::unordered_map<std::string, std::shared_ptr<BakgroundTask>> g_tasks;
static int g_taskNexId = 0;

struct ForamtedOut {
    std::string text;
    bool isError = false;
};

static ForamtedOut formatRunResult(const RunResult& r,
                                   const std::string& intents,
                                   int timeoutMs,
                                   const std::string& taskId,
                                   bool promoted,
                                   int64_t promotedAfterMs) {
    ForamtedOut out;
    if (promoted) {
        out.text = "[promoted to background task " + taskId + " after " +
                   std::to_string((int)promotedAfterMs) + " ms] (timeout_ms is in "
                   "milliseconds; poll msys2_bash_task with action=output/wait, "
                   "or cancel it if no longer needed)";
        out.isError = false;
        return out;
    }
    if (!r.error.empty()) {
        out.text = r.error;
        out.isError = true;
        return out;
    }
    std::string text;
    if (!r.combinedText.empty()) {
        text = r.combinedText;
    } else {
        if (!r.stdoutText.empty()) text += r.stdoutText;
        if (!r.stderrText.empty()) {
            if (!text.empty() && text.back() != '\n') text += '\n';
            text += "--- STDERR ---\n";
            text += r.stderrText;
        }
    }
    const std::string prog = progressSummary(r.progress);
    if (!prog.empty()) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += "[progress: " + prog + "]";
    }
    if (r.timedOut) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += "[timed out after " + std::to_string(timeoutMs) +
                " ms] (timeout_ms is in milliseconds)";
        out.isError = true;
    } else if (r.wasCancelled) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += "[cancelled]";
        out.isError = true;
    } else if (r.exitCode != 0) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += "[exit code: " + std::to_string(r.exitCode) + "]";
        // A non-zero exit code is normal command output, not a tool error.
    }
    if (text.empty()) text = "(no output)";
    out.text = text;
    return out;
}

static json makeRunMeta(const RunResult& r, const std::string& intents,
                        const std::string& taskId,
                        const std::string& extraKey = "",
                        const std::string& extraValue = "") {
    std::string prog = progressSummary(r.progress);
    json meta = {
        {"exit_code", r.exitCode},
        {"timed_out", r.timedOut},
        {"cancelled", r.wasCancelled},
        {"blocked_by_gate", r.blockedByGate},
        {"intent", intents},
        {"progress", prog}
    };
    if (!taskId.empty()) meta["task_id"] = taskId;
    if (!extraKey.empty()) meta[extraKey] = extraValue;
    return meta;
}

static void sendTextResult(const json& id, const std::string& text,
                           bool isError, const json& meta) {
    json result = {
        {"content", json::array({{{"type", "text"}, {"text", text}}})},
        {"isError", isError},
        {"_meta", meta}
    };
    sendJson(makeResult(id, result));
}

static std::shared_ptr<BakgroundTask> startBakgroundTask(
    const ServerConfig& cfg,
    const std::string& command,
    const std::string& cwd,
    const std::string& intents,
    const std::string& justification,
    int timeotMs,
    int internalTimeotMs,
    size_t maxOutputBytes,
    bool notify,
    bool wake,
    int stallWakeSeconds) {
    auto task = std::make_shared<BakgroundTask>();
    {
        std::lock_guard<std::mutex> lk(g_tasksMutex);
        task->id = "msys2-bash-" + std::to_string(++g_taskNexId);
        task->command = command;
        task->cwd = cwd;
        task->intents = intents;
        task->justification = justification;
        task->timeotMs = timeotMs;
        task->internalTimeotMs = internalTimeotMs;
        task->maxOutputBytes = maxOutputBytes;
        task->notify = notify;
        task->wake = wake;
        task->stallWakeSeconds = stallWakeSeconds;
        g_tasks[task->id] = task;
    }
    std::thread([task, cfg]() {
        RunResult r = runCommand(cfg, task->command, task->cwd,
                                 task->internalTimeotMs, task->maxOutputBytes,
                                 task->cancelled, task->justification);
        {
            std::lock_guard<std::mutex> lk(task->mtx);
            task->result = r;
            task->done = true;
            task->running = false;
        }
        if (task->notify) {
            ForamtedOut f = formatRunResult(r, task->intents, task->timeotMs,
                                            task->id, false, 0);
            json n = {
                {"jsonrpc", "2.0"},
                {"method", "notifications/msys2_bash_task_completed"},
                {"params", {
                    {"task_id", task->id},
                    {"done", true},
                    {"wake", task->wake},
                    {"content", f.text},
                    {"isError", f.isError}
                }}
            };
            sendJson(n);
        }
    }).detach();
    return task;
}

// (no prototype needed)

static std::shared_ptr<BakgroundTask> findTask(const std::string& id) {
    std::lock_guard<std::mutex> lk(g_tasksMutex);
    auto it = g_tasks.find(id);
    if (it == g_tasks.end()) return std::shared_ptr<BakgroundTask>();
    return it->second;
}

static bool taskDone(const std::shared_ptr<BakgroundTask>& task) {
    std::lock_guard<std::mutex> lk(task->mtx);
    return task->done;
}

static RunResult taskResultCopy(const std::shared_ptr<BakgroundTask>& task) {
    std::lock_guard<std::mutex> lk(task->mtx);
    return task->result;
}

static void sleepBrief() {
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
}

// ---- Tool call processors ----

static void processBashToolCall(json id, const json& params,
                                const ServerConfig& cfg,
                                std::shared_ptr<ActiveRequest> activeReq) {
    const json args = params.value("arguments", json::object());
    const std::string command = args.value("command", "");
    const std::string cwd = args.value("cwd", "");
    const std::string intents = args.value("intent", "");
    const std::string justification = args.value("justification", "");
    const int timeoutMs = args.value("timeout_ms", 600000);
    int64_t rawMaxOutput = args.value("max_output_bytes", (int64_t)30000);
    if (rawMaxOutput < 0) rawMaxOutput = 0;
    constexpr int64_t kMaxOutputCap = 16 * 1024 * 1024;
    if (rawMaxOutput > kMaxOutputCap) rawMaxOutput = kMaxOutputCap;
    const size_t maxOutputBytes = (size_t)rawMaxOutput;
    const bool runInBakground = args.value("run_in_background", false);
    const bool notify = args.value("notify", true);
    const bool wake = args.value("wake", false);
    const int stallWakeSeconds = args.value("stall_wake_seconds", 0);

    if (runInBakground) {
        auto task = startBakgroundTask(cfg, command, cwd, intents, justification,
                                       timeoutMs, timeoutMs, maxOutputBytes,
                                       notify, wake, stallWakeSeconds);
        std::string text = "[background task started: " + task->id + "] "
                           "poll with msys2_bash_task (action=output/wait/cancel)";
        json meta = {
            {"task_id", task->id},
            {"running", true},
            {"intent", intents}
        };
        sendTextResult(id, text, false, meta);
        return;
    }

    // Foreground: run in a task so that a time out can promote it to background
    // instead of killing the whole process tree.
    auto task = startBakgroundTask(cfg, command, cwd, intents, justification,
                                   timeoutMs, 0, maxOutputBytes,
                                   false, false, stallWakeSeconds);
    auto startTime = std::chrono::steady_clock::now();
    bool promotted = false;
    bool cancelling = false;
    int64_t promottedAfterMs = 0;

    while (!taskDone(task)) {
        if (activeReq->cancelled.load(std::memory_order_relaxed)) {
            task->cancelled.store(true, std::memory_order_relaxed);
            cancelling = true;
        }
        if (!cancelling && timeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count();
            if (elapsed >= timeoutMs) {
                promotted = true;
                promottedAfterMs = elapsed;
                break;
            }
        }
        sleepBrief();
    }

    if (promotted) {
        ForamtedOut f = formatRunResult(RunResult(), intents, timeoutMs,
                                        task->id, true, promottedAfterMs);
        json meta = {
            {"task_id", task->id},
            {"promoted", true},
            {"timed_out", true},
            {"intent", intents}
        };
        sendTextResult(id, f.text, false, meta);
        return; // keep the task in the registry
    }

    RunResult r = taskResultCopy(task);
    // Foreground task finished; remove it from the registry.
    {
        std::lock_guard<std::mutex> lk(g_tasksMutex);
        g_tasks.erase(task->id);
    }
    ForamtedOut f = formatRunResult(r, intents, timeoutMs, task->id, false, 0);
    json meta = makeRunMeta(r, intents, "");
    sendTextResult(id, f.text, f.isError, meta);
}

static void processTaskToolCall(json id, const json& params) {
    const json args = params.value("arguments", json::object());
    std::string action = args.value("action", "status");
    const std::string taskId = args.value("task_id", "");
    const int timeoutMs = args.value("timeout_ms", 600000);

    if (action == "list") {
        std::string text;
        {
            std::lock_guard<std::mutex> lk(g_tasksMutex);
            for (const auto& [tid, task] : g_tasks) {
                bool done = false;
                bool running = false;
                int exitCode = -1;
                {
                    std::lock_guard<std::mutex> lk2(task->mtx);
                    done = task->done;
                    running = task->running;
                    exitCode = task->result.exitCode;
                }
                text += tid;
                text += done ? "  done" : (running ? "  running" : "  ?");
                if (done) {
                    text += "  exit=";
                    text += std::to_string(exitCode);
                }
                text += "  ";
                text += task->command;
                text += "\n";
            }
        }
        if (text.empty()) text = "(no tasks)";
        json meta = {{"action", "list"}};
        sendTextResult(id, text, false, meta);
        return;
    }

    if (taskId.empty()) {
        sendJson(makeError(id, -32602, "task_id is required for action=" + action));
        return;
    }
    auto task = findTask(taskId);
    if (!task) {
        sendJson(makeError(id, -32602, "Unknown task id: " + taskId));
        return;
    }

    if (action == "cancel") {
        task->cancelled.store(true, std::memory_order_relaxed);
        json meta = {{"task_id", taskId}, {"cancelling", true}};
        sendTextResult(id, "Cancellation requested for task " + taskId + ".", false, meta);
        return;
    }

    if (action == "wait") {
        auto startTime = std::chrono::steady_clock::now();
        while (!taskDone(task)) {
            if (timeoutMs > 0) {
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - startTime).count();
                if (elapsed >= timeoutMs) break;
            }
            sleepBrief();
        }
    }

    if (!taskDone(task)) {
        if (action == "status") {
            json meta = {{"task_id", taskId}, {"running", true}, {"done", false}};
            sendTextResult(id, "Task " + taskId + " is still running.", false, meta);
        } else {
            json meta = {{"task_id", taskId}, {"running", true}, {"done", false}};
            sendTextResult(id, "Task " + taskId + " is still running.", false, meta);
        }
        return;
    }

    RunResult r = taskResultCopy(task);
    ForamtedOut f = formatRunResult(r, task->intents, task->timeotMs,
                                    taskId, false, 0);
    if (action == "status") {
        std::string text = "Task " + taskId + " is done (exit code " +
                           std::to_string(r.exitCode) + ").";
        json meta = makeRunMeta(r, task->intents, taskId);
        sendTextResult(id, text, false, meta);
    } else {
        json meta = makeRunMeta(r, task->intents, taskId);
        sendTextResult(id, f.text, f.isError, meta);
    }
}

// ---- One tool call on a worker thread ----

static void handleToolCallAsync(json id, json params, ServerConfig cfg) {
    const std::string reqKey = stringifyId(id);
    auto activeReq = std::make_shared<ActiveRequest>();
    {
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active[reqKey] = activeReq;
    }
    {
        std::lock_guard<std::mutex> lk(g_inflightMtx);
        ++g_inflight;
    }

    std::thread([id, params, cfg, activeReq, reqKey]() {
        try {
            const std::string name = params.value("name", "");
            if (isTaskToolName(name)) {
                processTaskToolCall(id, params);
            } else if (isToolName(name)) {
                processBashToolCall(id, params, cfg, activeReq);
            } else {
                sendJson(makeError(id, -32602,
                    "Unknown tool: " + name +
                    " (available tools: msys2_bash, msys2_bash_task)"));
            }
        } catch (const std::exception& e) {
            sendJson(makeError(id, -32603, std::string("Internal error: ") + e.what()));
        }
        {
            std::lock_guard<std::mutex> lk(g_activeMutex);
            g_active.erase(reqKey);
        }
        {
            std::lock_guard<std::mutex> lk(g_inflightMtx);
            if (--g_inflight == 0) g_inflightCv.notify_all();
        }
    }).detach();
}

static void handleCancelNotification(const json& params) {
    if (!params.contains("requestId")) return;
    const std::string key = stringifyId(params["requestId"]);
    std::lock_guard<std::mutex> lk(g_activeMutex);
    auto it = g_active.find(key);
    if (it != g_active.end()) {
        it->second->cancelled.store(true, std::memory_order_relaxed);
    }
}

#endif
