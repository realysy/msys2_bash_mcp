// msys2_bash_mcp - command execution: spawns MSYS2 bash inside a Job Object.

#pragma once

#ifndef MSYS2_BASH_MCP_RUN_COMMAND_H
#define MSYS2_BASH_MCP_RUN_COMMAND_H

#include "common.h"
#include "utf8.h"
#include "env_block.h"
#include "output_buffer.h"
#include "config.h"
#include "command_risk.h"

struct RunResult {
    std::string stdoutText;
    std::string stderrText;
    std::string combinedText;
    ProgressInfo progress;
    int exitCode = -1;
    bool timedOut = false;
    bool wasCancelled = false;
    bool blockedByGate = false;
    std::string error;
};

RunResult runCommand(
    const ServerConfig& cfg,
    const std::string& command,
    const std::string& cwd,
    int timeoutMs,
    size_t maxOutputBytes,
    std::atomic<bool>& cancelled,
    const std::string& justification = "");

#endif
