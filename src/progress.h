// msys2_bash_mcp - progress parsing for tool output.

#pragma once

#ifndef MSYS2_BASH_MCP_PROGRESS_H
#define MSYS2_BASH_MCP_PROGRESS_H

#include "common.h"

// ===================== Progress parsing =====================

struct ProgressInfo {
    bool valid = false;
    bool fromMarker = false;
    int64_t percent = -1; // 0..100, -1 unknown
    int64_t current = -1;
    int64_t total = -1;
    std::string unit;
    std::string message;

    void clear() {
        valid = false;
        fromMarker = false;
        percent = -1;
        current = -1;
        total = -1;
        unit.clear();
        message.clear();
    }
};

static std::string progressTrim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (unsigned char)s[b] <= ' ') ++b;
    while (e > b && (unsigned char)s[e - 1] <= ' ') --e;
    return s.substr(b, e - b);
}

static bool progressStartsWith(const std::string& s, const char* prefix) {
    size_t i = 0;
    while (prefix[i]) {
        if (i >= s.size() || s[i] != prefix[i]) return false;
        ++i;
    }
    return true;
}

static bool progressIsDigit(char c) {
    return c >= '0' && c <= '9';
}

static bool progressIsAlpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool parseUintAt(const std::string& s, size_t start, size_t& end,
                        int64_t& value) {
    size_t i = start;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i >= s.size() || !progressIsDigit(s[i])) return false;
    int64_t v = 0;
    while (i < s.size() && progressIsDigit(s[i])) {
        if (v < 1000000000) v = v * 10 + (s[i] - '0');
        ++i;
    }
    value = v;
    end = i;
    return true;
}

static void progressAssignFrom(ProgressInfo& dst, const ProgressInfo& src) {
    if (!src.valid) return;
    dst.valid = true;
    if (src.fromMarker) dst.fromMarker = true;
    if (src.percent >= 0) dst.percent = src.percent;
    if (src.current >= 0) dst.current = src.current;
    if (src.total >= 0) dst.total = src.total;
    if (!src.unit.empty()) dst.unit = src.unit;
    if (!src.message.empty()) dst.message = src.message;
}

// Parse an explicit JCODE_PROGRESS / JCODE_CHECKPOINT marker line.
static bool parseProgressMarkerLine(const std::string& rawLine, ProgressInfo& out) {
    const std::string line = progressTrim(rawLine);
    size_t prefixLen = 0;
    if (progressStartsWith(line, "JCODE_PROGRESS ")) {
        prefixLen = 15;
    } else if (progressStartsWith(line, "JCODE_CHECKPOINT ")) {
        prefixLen = 17;
    } else {
        return false;
    }
    const std::string payload = progressTrim(line.substr(prefixLen));
    if (payload.empty()) return false;
    json doc;
    try {
        doc = json::parse(payload);
    } catch (const std::exception&) {
        return false;
    }
    if (!doc.is_object()) return false;

    ProgressInfo p;
    p.valid = true;
    p.fromMarker = true;
    if (doc.contains("percent")) {
        int64_t pct = doc.value("percent", (int64_t)-1);
        if (pct >= 0 && pct <= 100) p.percent = pct;
    }
    if (doc.contains("current")) {
        int64_t cur = doc.value("current", (int64_t)-1);
        if (cur >= 0) p.current = cur;
    }
    if (doc.contains("total")) {
        int64_t tot = doc.value("total", (int64_t)-1);
        if (tot >= 0) p.total = tot;
    }
    if (doc.contains("unit") && doc["unit"].is_string()) {
        p.unit = doc["unit"].get<std::string>();
    }
    if (doc.contains("message") && doc["message"].is_string()) {
        p.message = doc["message"].get<std::string>();
    }
    if (p.percent < 0 && p.current >= 0 && p.total > 0) {
        p.percent = (p.current * 100) / p.total;
        if (p.percent > 100) p.percent = 100;
    }
    out = p;
    return true;
}

static std::string parseUnitAfter(const std::string& s, size_t pos) {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
    std::string unit;
    while (pos < s.size() &&
           (progressIsAlpha(s[pos]) || progressIsDigit(s[pos]) || s[pos] == '?')) {
        unit.push_back(s[pos]);
        ++pos;
        if (unit.size() >= 16) break;
    }
    // Strip a trailing plural 's' for common units so comparisons stay simple.
    return unit;
}

// Lightweight heuristic progress detection: percets, ratios, "n of m" and byte
// ratios. Used when the command does not emit explicit progress markers.
static bool parseProgressHeuristicLine(const std::string& rawLine, ProgressInfo& out) {
    const std::string line = rawLine;
    for (size_t i = 0; i < line.size(); ++i) {
        if (!progressIsDigit(line[i])) continue;
        if (i > 0 && (progressIsDigit(line[i - 1]) || progressIsAlpha(line[i - 1]))) continue;
        size_t end = 0;
        int64_t first = 0;
        if (!parseUintAt(line, i, end, first)) continue;

        size_t j = end;
        while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) ++j;

        // Percet: "42%" or "42 %".
        if (j < line.size() && line[j] == '%' && first >= 0 && first <= 100) {
            ProgressInfo p;
            p.valid = true;
            p.percent = first;
            out = p;
            return true;
        }

        // Ratio: "12/80 tests" or "12 / 80".
        if (j < line.size() && line[j] == '/') {
            size_t end2 = 0;
            int64_t second = 0;
            if (parseUintAt(line, j + 1, end2, second) && second > 0 &&
                first <= second) {
                ProgressInfo p;
                p.valid = true;
                p.current = first;
                p.total = second;
                p.percent = (first * 100) / second;
                p.unit = parseUnitAfter(line, end2);
                out = p;
                return true;
            }
        }

        // "12 of 80 tests".
        if (j + 2 <= line.size() &&
            (line[j] == 'o' || line[j] == 'O') &&
            (j + 1 < line.size() && (line[j + 1] == 'f' || line[j + 1] == 'F'))) {
            size_t end2 = 0;
            int64_t second = 0;
            if (parseUintAt(line, j + 2, end2, second) && second > 0 &&
                first <= second) {
                ProgressInfo p;
                p.valid = true;
                p.current = first;
                p.total = second;
                p.percent = (first * 100) / second;
                p.unit = parseUnitAfter(line, end2);
                out = p;
                return true;
            }
        }
    }
    return false;
}

static bool parseProgressLine(const std::string& rawLine, ProgressInfo& out) {
    if (parseProgressMarkerLine(rawLine, out)) return true;
    return parseProgressHeuristicLine(rawLine, out);
}

static std::string progressSummary(const ProgressInfo& p) {
    if (!p.valid) return "";
    std::string out;
    if (p.percent >= 0) {
        out += std::to_string((int)p.percent);
        out += "%";
    }
    if (p.current >= 0 && p.total > 0) {
        if (!out.empty()) out += " ";
        out += "(";
        out += std::to_string((int)p.current);
        out += "/";
        out += std::to_string((int)p.total);
        if (!p.unit.empty()) {
            out += " ";
            out += p.unit;
        }
        out += ")";
    } else if (!p.unit.empty()) {
        if (!out.empty()) out += " ";
        out += p.unit;
    }
    if (!p.message.empty()) {
        if (!out.empty()) out += " ";
        out += p.message;
    }
    return out;
}

// Shared progress state fed by both stdout and stderr reader threads.
struct ProgressSink {
    std::mutex mtx;
    ProgressInfo info;

    void feedLine(const std::string& line) {
        ProgressInfo p;
        if (parseProgressLine(line, p)) {
            std::lock_guard<std::mutex> lk(mtx);
            progressAssignFrom(info, p);
        }
    }

    ProgressInfo snapshot() {
        std::lock_guard<std::mutex> lk(mtx);
        return info;
    }
};

#endif
