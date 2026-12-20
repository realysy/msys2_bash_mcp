// msys2_bash_mcp - progress parsing for tool output.

#pragma once

#ifndef MSYS2_BASH_MCP_PROGRESS_H
#define MSYS2_BASH_MCP_PROGRESS_H

#include "common.h"

struct ProgressInfo {
    bool valid = false;
    bool fromMarker = false;
    int64_t percent = -1;
    int64_t current = -1;
    int64_t total = -1;
    std::string unit;
    std::string message;

    void clear();
};

bool parseProgressMarkerLine(const std::string& rawLine, ProgressInfo& out);
bool parseProgressLine(const std::string& rawLine, ProgressInfo& out);
std::string progressSummary(const ProgressInfo& p);

struct ProgressSink {
    std::mutex mtx;
    ProgressInfo info;

    void feedLine(const std::string& line);
    ProgressInfo snapshot();
};

#endif
