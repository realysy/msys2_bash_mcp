// msys2_bash_mcp - output buffering with head/tail truncation.

#pragma once

#ifndef MSYS2_BASH_MCP_OUTPUT_BUFFER_H
#define MSYS2_BASH_MCP_OUTPUT_BUFFER_H

#include "common.h"

// ===================== Output buffer with head/tail truncation =====================

struct OutputBuffer {
    std::string head;
    std::deque<char> tail;
    size_t tailBytes = 0;
    size_t headLimit;
    size_t tailLimit;
    size_t totalBytes = 0;
    bool truncated = false;

    explicit OutputBuffer(size_t maxBytes) {
        headLimit = maxBytes / 2;
        tailLimit = maxBytes - headLimit;
    }

    void append(const char* data, size_t len) {
        if (len == 0) return;
        totalBytes += len;

        if (tailLimit == 0) {
            truncated = true;
            return;
        }

        size_t i = 0;
        if (head.size() < headLimit) {
            size_t take = std::min(len, headLimit - head.size());
            head.append(data, take);
            i = take;
        }
        while (i < len) {
            if (tailBytes >= tailLimit) {
                tail.pop_front();
                --tailBytes;
                truncated = true;
            }
            tail.push_back(data[i]);
            ++tailBytes;
            ++i;
        }
    }

    std::string finalize() const {
        std::string out = head;
        if (truncated) {
            size_t omitted = totalBytes - head.size() - tail.size();
            out += "\n--- truncated " + std::to_string(omitted) + " bytes ---\n";
        }
        for (char c : tail) out.push_back(c);
        return out;
    }
};

static void readPipeToBuffer(HANDLE hPipe, OutputBuffer& buf) {
    char chunk[8192];
    DWORD bytesRead = 0;
    while (ReadFile(hPipe, chunk, sizeof(chunk), &bytesRead, nullptr) && bytesRead > 0) {
        buf.append(chunk, bytesRead);
    }
}

#endif
