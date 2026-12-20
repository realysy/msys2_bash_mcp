// msys2_bash_mcp - MCP stdio JSON-RPC plumbing: schema, dispatch and cancellation.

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
         "Supports cancellation via notifications/cancelled, and truncates output "
         "(head + tail) to max_output_bytes to keep responses bounded."},
        {"inputSchema", {
            {"type", "object"},
            {"properties", {
                {"command", {
                    {"type", "string"},
                    {"description", "Bash command line to execute."}
                }},
                {"cwd", {
                    {"type", "string"},
                    {"description", "Working directory. Defaults to the MCP server's cwd, "
                                    "which is usually the jcode project root."}
                }},
                {"timeout_ms", {
                    {"type", "integer"},
                    {"description", "Timeout in milliseconds. Default 600000 (10 min). "
                                    "Kills the whole process tree on timeout."}
                }},
                {"max_output_bytes", {
                    {"type", "integer"},
                    {"description", "Maximum output bytes per stream (stdout, stderr). "
                                    "Default 4194304 (4 MiB). Head and tail are kept; "
                                    "the middle is elided with a marker."}
                }},
            }},
            {"required", json::array({"command"})}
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
            if (!isToolName(name)) {
                sendJson(makeError(id, -32602,
                    "Unknown tool: " + name +
                    " (available tools: msys2_bash)"));
                std::lock_guard<std::mutex> lk(g_activeMutex);
                g_active.erase(reqKey);
                std::lock_guard<std::mutex> lk2(g_inflightMtx);
                if (--g_inflight == 0) g_inflightCv.notify_all();
                return;
            }

            const json args = params.value("arguments", json::object());
            const std::string command = args.value("command", "");
            const std::string cwd = args.value("cwd", "");
            const int timeoutMs = args.value("timeout_ms", 600000);
            int64_t rawMaxOutput =
                args.value("max_output_bytes", (int64_t)(4 * 1024 * 1024));
            if (rawMaxOutput < 0) rawMaxOutput = 0;
            constexpr int64_t kMaxOutputCap = 64 * 1024 * 1024;
            if (rawMaxOutput > kMaxOutputCap) rawMaxOutput = kMaxOutputCap;
            const size_t maxOutputBytes = (size_t)rawMaxOutput;

            RunResult r = runCommand(
                cfg, command, cwd, timeoutMs, maxOutputBytes, activeReq->cancelled);

            std::string text;
            bool isError = false;

            if (!r.error.empty()) {
                text = r.error;
                isError = true;
            } else {
                if (!r.stdoutText.empty()) text += r.stdoutText;
                if (!r.stderrText.empty()) {
                    if (!text.empty() && text.back() != '\n') text += '\n';
                    text += "--- STDERR ---\n";
                    text += r.stderrText;
                }
                if (r.timedOut) {
                    if (!text.empty() && text.back() != '\n') text += '\n';
                    text += "[timed out after " + std::to_string(timeoutMs) + " ms]";
                    isError = true;
                } else if (r.wasCancelled) {
                    if (!text.empty() && text.back() != '\n') text += '\n';
                    text += "[cancelled]";
                    isError = true;
                } else if (r.exitCode != 0) {
                    if (!text.empty() && text.back() != '\n') text += '\n';
                    text += "[exit code: " + std::to_string(r.exitCode) + "]";
                    isError = true;
                }
                if (text.empty()) text = "(no output)";
            }

            json result = {
                {"content", json::array({{{"type", "text"}, {"text", text}}})},
                {"isError", isError}
            };
            sendJson(makeResult(id, result));
        } catch (const std::exception& e) {
            sendJson(makeError(id, -32603, std::string("Internal error: ") + e.what()));
        }
        std::lock_guard<std::mutex> lk(g_activeMutex);
        g_active.erase(reqKey);
        std::lock_guard<std::mutex> lk2(g_inflightMtx);
        if (--g_inflight == 0) g_inflightCv.notify_all();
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
