// msys2_bash_mcp - server configuration, path mapping and denied-command filtering.

#pragma once

#ifndef MSYS2_BASH_MCP_CONFIG_H
#define MSYS2_BASH_MCP_CONFIG_H

#include "common.h"
#include "utf8.h"

struct DenyRule {
    std::string pattern;
    std::string message;
    std::regex regex;
};

struct ServerConfig {
    std::wstring msys2Root; // e.g. L"E:\\msys2\\msys64"
    std::string msystem;    // e.g. "UCRT64"
    std::vector<DenyRule> denyRules; // forbidden command patterns
};

static bool fileExists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

// Translate an MSYS2/POSIX-style path to a Windows path so callers can pass
// things like "/d/mycode" or "/cygdrive/d/mycode" as cwd (CreateProcessW
// requires a Windows path such as "D:\\mycode"). Windows-style and relative
// paths are returned unchanged.
static std::wstring msysPathToWindows(const std::wstring& path) {
    if (path.size() < 2 || path[0] != L'/') return path;

    std::wstring drive;
    size_t restPos = 0;

    if (path.size() >= 11 && path.compare(0, 10, L"/cygdrive/") == 0 &&
        iswalpha(path[10])) {
        drive.push_back((wchar_t)towupper(path[10]));
        restPos = 11;
    } else if (iswalpha(path[1]) &&
               (path.size() == 2 || path[2] == L'/')) {
        drive.push_back((wchar_t)towupper(path[1]));
        restPos = 2;
    } else {
        return path;
    }

    std::wstring out = drive + L":";
    if (restPos >= path.size()) {
        // "/d" -> "D:\"
        out += L"\\";
        return out;
    }
    // restPos points at '/'.
    std::wstring rest = path.substr(restPos);
    for (auto& c : rest) {
        if (c == L'/') c = L'\\';
    }
    if (rest.empty() || rest[0] != L'\\') out += L"\\";
    out += rest;
    return out;
}

// ===================== Forbidden-command configuration =====================
//
// Configuration sources (both optional):
//   1. MSYS2_BASH_CONFIG: path to a JSON file:
//        { "denied_commands": [
//            "rm\\s+-rf",
//            { "pattern": "shutdown", "message": "shutting down is blocked",
//              "case_sensitive": true }
//        ] }
//      A top-level array is also accepted as the denied_commands list.
//   2. MSYS2_BASH_DENY_COMMANDS: either a JSON array of the same entries, or
//      newline-separated patterns.
// Patterns are ECMAScript regular expressions searched against the raw command
// line (case-insensitive unless "case_sensitive": true).

static bool compileDenyRule(const std::string& pattern, const std::string& message,
                            bool caseSensitive, std::vector<DenyRule>& out,
                            std::string& err) {
    if (pattern.empty()) {
        err = "denied command pattern must not be empty";
        return false;
    }
    auto flags = std::regex::ECMAScript;
    if (!caseSensitive) flags |= std::regex::icase;
    try {
        out.push_back(DenyRule{pattern, message, std::regex(pattern, flags)});
    } catch (const std::regex_error& e) {
        err = "invalid denied command pattern '" + pattern + "': " + e.what();
        return false;
    }
    return true;
}

static bool appendDenyRulesFromJson(const json& arr, std::vector<DenyRule>& out,
                                    std::string& err) {
    if (!arr.is_array()) {
        err = "denied_commands must be an array";
        return false;
    }
    for (const auto& item : arr) {
        std::string pattern;
        std::string message;
        bool caseSensitive = false;
        if (item.is_string()) {
            pattern = item.get<std::string>();
        } else if (item.is_object()) {
            if (!item.contains("pattern") || !item["pattern"].is_string()) {
                err = "denied_commands object entry requires a string \"pattern\"";
                return false;
            }
            pattern = item["pattern"].get<std::string>();
            if (item.contains("message") && item["message"].is_string()) {
                message = item["message"].get<std::string>();
            }
            if (item.contains("case_sensitive")) {
                if (!item["case_sensitive"].is_boolean()) {
                    err = "denied_commands \"case_sensitive\" must be a boolean";
                    return false;
                }
                caseSensitive = item["case_sensitive"].get<bool>();
            }
        } else {
            err = "denied_commands entries must be strings or objects";
            return false;
        }
        if (!compileDenyRule(pattern, message, caseSensitive, out, err)) return false;
    }
    return true;
}

static std::string trimWhitespace(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (unsigned char)s[b] <= ' ') ++b;
    while (e > b && (unsigned char)s[e - 1] <= ' ') --e;
    return s.substr(b, e - b);
}

static bool parseDenyRulesEnv(const std::string& raw, std::vector<DenyRule>& out,
                              std::string& err) {
    std::string trimmed = trimWhitespace(raw);
    if (trimmed.empty()) return true;

    if (trimmed[0] == '[') {
        try {
            json arr = json::parse(trimmed);
            return appendDenyRulesFromJson(arr, out, err);
        } catch (const std::exception& e) {
            err = std::string("invalid JSON in MSYS2_BASH_DENY_COMMANDS: ") + e.what();
            return false;
        }
    }

    // Newline-separated patterns.
    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t nl = raw.find('\n', pos);
        std::string line = raw.substr(pos, nl == std::string::npos ? std::string::npos
                                                                   : nl - pos);
        std::string pattern = trimWhitespace(line);
        if (!pattern.empty()) {
            if (!compileDenyRule(pattern, "", false, out, err)) return false;
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return true;
}

static bool readUtf8File(const std::wstring& path, std::string& out, std::string& err) {
    std::wstring winPath = msysPathToWindows(path);
    HANDLE h = CreateFileW(winPath.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        err = "cannot open config file '" + wideToUtf8(winPath) +
              "' (error " + std::to_string(e) + ")";
        return false;
    }
    char buf[8192];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
        out.append(buf, n);
    }
    CloseHandle(h);
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF &&
        (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF) {
        out.erase(0, 3);
    }
    return true;
}

static bool loadSecurityConfig(ServerConfig& cfg, std::string& err) {
    if (const char* path = std::getenv("MSYS2_BASH_CONFIG")) {
        if (*path) {
            std::string text;
            if (!readUtf8File(utf8ToWide(path), text, err)) return false;
            json doc;
            try {
                doc = json::parse(text);
            } catch (const std::exception& e) {
                err = std::string("invalid JSON in MSYS2_BASH_CONFIG: ") + e.what();
                return false;
            }
            if (doc.is_array()) {
                if (!appendDenyRulesFromJson(doc, cfg.denyRules, err)) return false;
            } else if (doc.is_object()) {
                if (doc.contains("denied_commands")) {
                    if (!appendDenyRulesFromJson(doc["denied_commands"],
                                                 cfg.denyRules, err)) {
                        return false;
                    }
                }
            } else {
                err = "MSYS2_BASH_CONFIG must contain a JSON object or array";
                return false;
            }
        }
    }
    if (const char* deny = std::getenv("MSYS2_BASH_DENY_COMMANDS")) {
        if (!parseDenyRulesEnv(deny, cfg.denyRules, err)) return false;
    }
    return true;
}

static bool isCommandDenied(const std::vector<DenyRule>& rules,
                            const std::string& command, std::string& reason) {
    for (const auto& rule : rules) {
        if (std::regex_search(command, rule.regex)) {
            reason = "Blocked by configuration: command matches denied pattern '" +
                     rule.pattern + "'";
            if (!rule.message.empty()) reason += " (" + rule.message + ")";
            return true;
        }
    }
    return false;
}

#endif
