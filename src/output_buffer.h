// msys2_bash_mcp - output buffering with head/tail truncation.

#pragma once

#ifndef MSYS2_BASH_MCP_OUTPUT_BUFFER_H
#define MSYS2_BASH_MCP_OUTPUT_BUFFER_H

#include "common.h"
#include "progress.h"

size_t utf8CompleteEnd(const std::string& s);
void trimTrailingIncompleteUtf8(std::string& s);

struct OutputBuffer {
    std::string head;
    std::deque<char> tail;
    size_t tailBytes = 0;
    size_t headLimit;
    size_t tailLimit;
    size_t totalBytes = 0;
    bool truncated = false;

    explicit OutputBuffer(size_t maxBytes);
    void append(const char* data, size_t len);
    std::string finalize() const;
};

struct MergedOutput {
    std::mutex mtx;
    OutputBuffer buffer;
    bool atLineStart = true;
    bool lastWasStderr = false;

    explicit MergedOutput(size_t maxBytes);
    void appendStderr(const char* data, size_t len);
    void append(const char* data, size_t len, bool isStderr);
    std::string finalize();
};

void readPipeToBuffer(HANDLE hPipe, OutputBuffer& buf,
                      ProgressSink* progress = nullptr,
                      MergedOutput* merged = nullptr,
                      bool isStderr = false);

#endif
