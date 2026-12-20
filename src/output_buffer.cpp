// msys2_bash_mcp - output buffering with head/tail truncation.

#include "output_buffer.h"

static bool isUtf8Continuation(char c) {
    return ((unsigned char)c & 0xC0) == 0x80;
}

static size_t utf8SequenceLength(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

size_t utf8CompleteEnd(const std::string& s) {
    const size_t n = s.size();
    if (n == 0) return 0;
    size_t i = n - 1;
    if ((unsigned char)s[i] < 0x80) return n;
    size_t cont = 0;
    while (cont < 3 && i > 0 && isUtf8Continuation(s[i])) {
        ++cont;
        --i;
    }
    unsigned char lead = (unsigned char)s[i];
    if (isUtf8Continuation(lead)) {
        return i + 1;
    }
    size_t expected = utf8SequenceLength(lead);
    size_t available = n - i;
    if (expected > available) return i;
    return n;
}

void trimTrailingIncompleteUtf8(std::string& s) {
    size_t keep = utf8CompleteEnd(s);
    if (keep < s.size()) s.erase(keep, s.size() - keep);
}

static void dropLeadingUtf8Continuations(std::deque<char>& tail, size_t& tailBytes,
                                        bool& truncated) {
    while (tailBytes > 0) {
        bool isCont = false;
        for (char c : tail) {
            isCont = isUtf8Continuation(c);
            break;
        }
        if (!isCont) break;
        tail.pop_front();
        --tailBytes;
        truncated = true;
    }
}

OutputBuffer::OutputBuffer(size_t maxBytes) {
    headLimit = maxBytes / 2;
    tailLimit = maxBytes - headLimit;
}

void OutputBuffer::append(const char* data, size_t len) {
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
    if (tailBytes > 0) {
        dropLeadingUtf8Continuations(tail, tailBytes, truncated);
    }
}

std::string OutputBuffer::finalize() const {
    std::string trimmedHead = head;
    trimTrailingIncompleteUtf8(trimmedHead);
    std::string out = trimmedHead;
    if (truncated) {
        size_t omitted = totalBytes - trimmedHead.size() - tail.size();
        out += "\n--- truncated " + std::to_string(omitted) + " bytes ---\n";
    }
    for (char c : tail) out.push_back(c);
    return out;
}

MergedOutput::MergedOutput(size_t maxBytes) : buffer(maxBytes) {}

void MergedOutput::appendStderr(const char* data, size_t len) {
    size_t i = 0;
    while (i < len) {
        if (atLineStart) {
            buffer.append("[stderr] ", 9);
            atLineStart = false;
        }
        size_t j = i;
        while (j < len && data[j] != '\n') ++j;
        if (j > i) buffer.append(data + i, j - i);
        if (j < len && data[j] == '\n') {
            buffer.append("\n", 1);
            atLineStart = true;
            i = j + 1;
            if (i < len && data[i] == '\n') {
                buffer.append("\n", 1);
                i++;
            }
        } else {
            i = len;
        }
    }
    if (len > 0) lastWasStderr = true;
}

void MergedOutput::append(const char* data, size_t len, bool isStderr) {
    if (len == 0) return;
    std::lock_guard<std::mutex> lk(mtx);
    if (isStderr) {
        if (!lastWasStderr && !atLineStart) {
            buffer.append("\n", 1);
            atLineStart = true;
        }
        appendStderr(data, len);
        return;
    }
    if (lastWasStderr) {
        if (!atLineStart) {
            buffer.append("\n", 1);
            atLineStart = true;
        }
        lastWasStderr = false;
    }
    buffer.append(data, len);
    atLineStart = (data[len - 1] == '\n');
}

std::string MergedOutput::finalize() {
    std::lock_guard<std::mutex> lk(mtx);
    return buffer.finalize();
}

void readPipeToBuffer(HANDLE hPipe, OutputBuffer& buf,
                      ProgressSink* progress, MergedOutput* merged,
                      bool isStderr) {
    char chunk[8192];
    DWORD bytesRead = 0;
    std::string pendingLine;
    while (ReadFile(hPipe, chunk, sizeof(chunk), &bytesRead, nullptr) && bytesRead > 0) {
        buf.append(chunk, bytesRead);
        if (merged) merged->append(chunk, bytesRead, isStderr);
        if (progress) {
            for (DWORD i = 0; i < bytesRead; ++i) {
                if (chunk[i] == '\n') {
                    progress->feedLine(pendingLine);
                    pendingLine.clear();
                } else if (pendingLine.size() < 4096) {
                    pendingLine.push_back(chunk[i]);
                }
            }
        }
    }
    if (progress && !pendingLine.empty()) {
        progress->feedLine(pendingLine);
    }
}
