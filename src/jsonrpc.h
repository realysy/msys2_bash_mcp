// msys2_bash_mcp - MCP stdio JSON-RPC plumbing: schema, dispatch, cancellation
// and background-task management.

#pragma once

#ifndef MSYS2_BASH_MCP_JSONRPC_H
#define MSYS2_BASH_MCP_JSONRPC_H

#include "common.h"
#include "config.h"
#include "run_command.h"

struct ActiveRequest {
    std::atomic<bool> cancelled{false};
};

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

struct ForamtedOut {
    std::string text;
    bool isError = false;
};

extern std::mutex g_activeMutex;
extern std::unordered_map<std::string, std::shared_ptr<ActiveRequest>> g_active;
extern int g_inflight;
extern std::mutex g_inflightMtx;
extern std::condition_variable g_inflightCv;
extern std::mutex g_tasksMutex;
extern std::unordered_map<std::string, std::shared_ptr<BakgroundTask>> g_tasks;

void sendJson(const json& j);
json makeError(const json& id, int code, const std::string& msg);
json makeResult(const json& id, const json& result);
std::string stringifyId(const json& id);
json buildToolSchema();
json buildTaskToolSchema();
bool isToolName(const std::string& name);
bool isTaskToolName(const std::string& name);
ForamtedOut formatRunResult(const RunResult& r,
                            const std::string& intents,
                            int timeoutMs,
                            const std::string& taskId,
                            bool promoted,
                            int64_t promotedAfterMs);
std::shared_ptr<BakgroundTask> startBakgroundTask(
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
    int stallWakeSeconds);
bool taskDone(const std::shared_ptr<BakgroundTask>& task);
RunResult taskResultCopy(const std::shared_ptr<BakgroundTask>& task);
void sleepBrief();
void handleToolCallAsync(json id, json params, ServerConfig cfg);
void handleCancelNotification(const json& params);

#endif
