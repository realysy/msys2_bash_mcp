// msys2_bash_mcp
//
// A minimal MCP stdio server exposing a single tool `msys2_bash` that runs
// commands inside MSYS2 bash on Windows (UCRT64 by default).
//
// Feature set:
//  - One bash process per tools/call, managed by a Windows Job Object so
//    timeouts and cancellation kill the entire process tree (cmake -> gcc ->
//    cc1plus, etc.).
//  - Concurrent tool calls: each request runs on its own std::thread; only
//    writes to stdout are serialized.
//  - notifications/cancelled support: cancelling a request sets a flag that
//    the runner loop polls; on cancellation the Job Object is terminated.
//  - Output truncation via max_output_bytes: head + tail are kept, the middle
//    is elided with a marker. Prevents huge cmake / ninja logs blowing up
//    the context window.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <deque>
#include <memory>
#include <mutex>
#include <regex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using json = nlohmann::json;

// ===================== UTF-8 / UTF-16 conversion =====================

static std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), len);
    return w;
}

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), len, nullptr, nullptr);
    return s;
}

// Escape an argument for CommandLineToArgvW-compatible parsing, then wrap it
// in double quotes. This matches what the CRT (and therefore Cygwin/MSYS2
// bash.exe) expects when receiving argv from CreateProcess.
static std::wstring escapeArg(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 2);
    out.push_back(L'"');
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'"') {
            out += L"\\\"";
        } else if (s[i] == L'\\') {
            size_t count = 1;
            while (i + 1 < s.size() && s[i + 1] == L'\\') {
                ++count;
                ++i;
            }
            // Backslashes before a quote or at end-of-string must be doubled.
            if (i + 1 >= s.size() || s[i + 1] == L'"') {
                out.append(count * 2, L'\\');
            } else {
                out.append(count, L'\\');
            }
        } else {
            out.push_back(s[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

static std::wstring upperW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towupper(c);
    return s;
}

// Extract the variable name from an environment entry (for sorting).
static std::wstring envEntryNameUpper(const std::wstring& entry) {
    auto eq = entry.find(L'=');
    if (eq == std::wstring::npos) return upperW(entry);
    if (eq == 0) {
        // Pseudo entry like "=C:=C:\...": the name is up to the second '='.
        auto eq2 = entry.find(L'=', 1);
        return upperW(eq2 != std::wstring::npos ? entry.substr(0, eq2) : entry);
    }
    return upperW(entry.substr(0, eq));
}

// Build a UTF-16 environment block by copying the current process env and
// applying overrides. Windows env var names are case-insensitive.
static std::vector<wchar_t> buildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides)
{
    std::vector<wchar_t> block;

    std::unordered_map<std::wstring, std::wstring> valueByUpper;
    std::unordered_map<std::wstring, std::wstring> originalName;
    for (const auto& [k, v] : overrides) {
        std::wstring uk = upperW(k);
        valueByUpper[uk] = v;
        originalName[uk] = k;
    }
    std::unordered_set<std::wstring> applied;

    wchar_t* env = GetEnvironmentStringsW();
    if (env) {
        const wchar_t* p = env;
        while (*p) {
            std::wstring entry(p);
            auto eq = entry.find(L'=');
            // Skip Windows's pseudo entries like "=C:=C:\...".
            if (eq != std::wstring::npos && eq > 0) {
                std::wstring name = entry.substr(0, eq);
                std::wstring uk = upperW(name);
                auto it = valueByUpper.find(uk);
                if (it != valueByUpper.end()) {
                    std::wstring newEntry = name + L"=" + it->second;
                    block.insert(block.end(), newEntry.begin(), newEntry.end());
                    block.push_back(L'\0');
                    applied.insert(uk);
                } else {
                    block.insert(block.end(), entry.begin(), entry.end());
                    block.push_back(L'\0');
                }
            } else {
                block.insert(block.end(), entry.begin(), entry.end());
                block.push_back(L'\0');
            }
            p += entry.size() + 1;
        }
        FreeEnvironmentStringsW(env);
    }

    for (const auto& [uk, v] : valueByUpper) {
        if (applied.count(uk)) continue;
        std::wstring entry = originalName[uk] + L"=" + v;
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }

    // Issue: CreateProcess expects environment block entries sorted by
    // variable name, case-insensitively. Parse the assembled block, sort,
    // and rebuild it (dropping the temporary single trailing NUL).
    {
        std::vector<std::wstring> entries;
        size_t i = 0;
        while (i < block.size() && block[i] != L'\0') {
            size_t start = i;
            while (i < block.size() && block[i] != L'\0') ++i;
            entries.emplace_back(block.begin() + (std::ptrdiff_t)start,
                                 block.begin() + (std::ptrdiff_t)i);
            ++i; // skip NUL separator
        }
        std::sort(entries.begin(), entries.end(),
                  [](const std::wstring& a, const std::wstring& b) {
                      return envEntryNameUpper(a) < envEntryNameUpper(b);
                  });
        block.clear();
        for (const auto& entry : entries) {
            block.insert(block.end(), entry.begin(), entry.end());
            block.push_back(L'\0');
        }
    }

    block.push_back(L'\0'); // double-NUL terminator
    return block;
}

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

// ===================== Command execution =====================

struct RunResult {
    std::string stdoutText;
    std::string stderrText;
    int exitCode = -1;
    bool timedOut = false;
    bool wasCancelled = false;
    std::string error; // non-empty => could not even start / setup failed
};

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

static RunResult runCommand(
    const ServerConfig& cfg,
    const std::string& command,
    const std::string& cwd,
    int timeoutMs,
    size_t maxOutputBytes,
    std::atomic<bool>& cancelled)
{
    RunResult result;

    {
        std::string denied;
        if (isCommandDenied(cfg.denyRules, command, denied)) {
            result.error = denied;
            return result;
        }
    }

    std::wstring bashPath = cfg.msys2Root + L"\\usr\\bin\\bash.exe";
    if (!fileExists(bashPath)) {
        result.error = "bash.exe not found at " + wideToUtf8(bashPath) +
                       ". Set MSYS2_ROOT to your MSYS2 installation directory.";
        return result;
    }

    // Build: "<bashPath>" --login -c "<escaped command>"
    std::wstring cmdline;
    cmdline.reserve(bashPath.size() + command.size() + 64);
    cmdline += L"\"";
    cmdline += bashPath;
    cmdline += L"\" --login -c ";
    cmdline += escapeArg(utf8ToWide(command));

    auto envBlock = buildEnvBlock({
        {L"MSYSTEM", utf8ToWide(cfg.msystem)},
        {L"CHERE_INVOKING", L"1"},
    });

    // ---- Pipes ----
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};

    HANDLE hOutRead = nullptr, hOutWrite = nullptr;
    HANDLE hErrRead = nullptr, hErrWrite = nullptr;

    auto closePipes = [&]() {
        if (hOutRead) { CloseHandle(hOutRead); hOutRead = nullptr; }
        if (hOutWrite) { CloseHandle(hOutWrite); hOutWrite = nullptr; }
        if (hErrRead) { CloseHandle(hErrRead); hErrRead = nullptr; }
        if (hErrWrite) { CloseHandle(hErrWrite); hErrWrite = nullptr; }
    };

    if (!CreatePipe(&hOutRead, &hOutWrite, &sa, 0) ||
        !CreatePipe(&hErrRead, &hErrWrite, &sa, 0))
    {
        DWORD err = GetLastError();
        closePipes();
        result.error = "CreatePipe failed (error " + std::to_string(err) + ")";
        return result;
    }

    // Read ends must not be inherited by the child.
    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

    // ---- stdin = NUL ----
    HANDLE hNul = CreateFileW(
        L"NUL", GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa, OPEN_EXISTING, 0, nullptr);
    if (hNul == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        closePipes();
        result.error = "CreateFile(NUL) failed (error " + std::to_string(err) + ")";
        return result;
    }

    // ---- Job Object (KILL_ON_JOB_CLOSE + TerminateJobObject) ----
    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    // ---- STARTUPINFOEX with explicit handle inheritance list ----
    STARTUPINFOEXW siex{};
    siex.StartupInfo.cb = sizeof(siex);
    siex.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    siex.StartupInfo.hStdOutput = hOutWrite;
    siex.StartupInfo.hStdError = hErrWrite;
    siex.StartupInfo.hStdInput = hNul;

    HANDLE inheritList[3] = {hOutWrite, hErrWrite, hNul};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    LPPROC_THREAD_ATTRIBUTE_LIST attrList =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    bool attrInitialized =
        InitializeProcThreadAttributeList(attrList, 1, 0, &attrSize) != FALSE;
    bool attrOk = attrInitialized &&
        UpdateProcThreadAttribute(attrList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  inheritList, sizeof(inheritList),
                                  nullptr, nullptr) != FALSE;
    if (!attrOk) {
        DWORD err = GetLastError();
        if (attrInitialized) DeleteProcThreadAttributeList(attrList);
        CloseHandle(hNul);
        closePipes();
        if (hJob) CloseHandle(hJob);
        result.error = "ProcThreadAttribute setup failed (error " +
                       std::to_string(err) + ")";
        return result;
    }
    siex.lpAttributeList = attrList;

    // ---- cwd ----
    std::wstring cwdW;
    std::vector<wchar_t> cwdBuf;
    LPCWSTR lpCwd = nullptr;
    if (!cwd.empty()) {
        cwdW = msysPathToWindows(utf8ToWide(cwd));
        cwdBuf.assign(cwdW.begin(), cwdW.end());
        cwdBuf.push_back(L'\0');
        lpCwd = cwdBuf.data();
    }

    // ---- CreateProcess (suspended, then assign to job, then resume) ----
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        nullptr,
        cmdline.data(),
        nullptr,
        nullptr,
        TRUE, // inherit only the handles in PROC_THREAD_ATTRIBUTE_HANDLE_LIST
        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
            EXTENDED_STARTUPINFO_PRESENT,
        envBlock.data(),
        lpCwd,
        &siex.StartupInfo,
        &pi);

    DeleteProcThreadAttributeList(attrList);

    // Parent no longer needs the write ends or the NUL handle.
    CloseHandle(hOutWrite); hOutWrite = nullptr;
    CloseHandle(hErrWrite); hErrWrite = nullptr;
    CloseHandle(hNul); hNul = nullptr;

    if (!ok) {
        DWORD err = GetLastError();
        closePipes();
        if (hJob) CloseHandle(hJob);
        result.error = "CreateProcess failed (error " + std::to_string(err) + ")";
        return result;
    }

    if (hJob && !AssignProcessToJobObject(hJob, pi.hProcess)) {
        // Fall back to TerminateProcess if the job cannot be used.
        CloseHandle(hJob);
        hJob = nullptr;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    // ---- Reader threads ----
    OutputBuffer outBuf(maxOutputBytes);
    OutputBuffer errBuf(maxOutputBytes);

    std::thread outThread([hOutRead, &outBuf]() { readPipeToBuffer(hOutRead, outBuf); });
    std::thread errThread([hErrRead, &errBuf]() { readPipeToBuffer(hErrRead, errBuf); });

    // ---- Wait loop: poll for cancel and timeout ----
    const auto startTime = std::chrono::steady_clock::now();
    while (true) {
        if (cancelled.load(std::memory_order_relaxed)) {
            if (hJob) TerminateJobObject(hJob, 1);
            else TerminateProcess(pi.hProcess, 1);
            result.wasCancelled = true;
            break;
        }

        DWORD waitRes = WaitForSingleObject(pi.hProcess, 100);
        if (waitRes == WAIT_OBJECT_0) break;

        if (timeoutMs > 0) {
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count();
            if (elapsedMs >= timeoutMs) {
                if (hJob) TerminateJobObject(hJob, 124);
                else TerminateProcess(pi.hProcess, 124);
                result.timedOut = true;
                break;
            }
        }
    }

    // Ensure the process is actually gone (TerminateJobObject is async-ish).
    WaitForSingleObject(pi.hProcess, 5000);

    DWORD exitCode = 0;
    if (GetExitCodeProcess(pi.hProcess, &exitCode)) {
        result.exitCode = (int)exitCode;
    }

    // Readers see EOF now that the child and all its descendants are dead.
    outThread.join();
    errThread.join();

    CloseHandle(hOutRead);
    CloseHandle(hErrRead);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);

    result.stdoutText = outBuf.finalize();
    result.stderrText = errBuf.finalize();
    return result;
}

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
         "in the MSYS2 environment. Paths can use MSYS2 conventions (/c/..., /e/...). "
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
            if (name != "msys2_bash") {
                sendJson(makeError(id, -32602, "Unknown tool: " + name));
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

// ===================== main =====================

int main() {
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);

    ServerConfig cfg;
    {
        std::string root = "E:\\msys2\\msys64";
        if (const char* env = std::getenv("MSYS2_ROOT")) root = env;
        cfg.msys2Root = utf8ToWide(root);

        std::string msys = "UCRT64";
        if (const char* env = std::getenv("MSYSTEM")) msys = env;
        cfg.msystem = msys;
    }
    {
        std::string err;
        if (!loadSecurityConfig(cfg, err)) {
            std::fprintf(stderr, "msys2_bash_mcp: configuration error: %s\n",
                         err.c_str());
            std::fflush(stderr);
            return 1;
        }
    }

    char buf[4096];
    std::string line;

    while (true) {
        // Read one line (LF-terminated; tolerate CRLF).
        line.clear();
        while (true) {
            if (!fgets(buf, sizeof(buf), stdin)) {
                if (line.empty()) {
                    std::unique_lock<std::mutex> lk(g_inflightMtx);
                    g_inflightCv.wait(lk, [] { return g_inflight == 0; });
                    return 0;
                }
                break;
            }
            line += buf;
            if (!line.empty() && line.back() == '\n') {
                line.pop_back();
                if (!line.empty() && line.back() == '\r') line.pop_back();
                break;
            }
        }
        if (line.empty()) continue;

        json msg;
        try {
            msg = json::parse(line);
        } catch (const std::exception&) {
            continue; // ignore malformed
        }

        try {
            const std::string method = msg.value("method", "");
            const json id = msg.contains("id") ? msg["id"] : json();
            const json params = msg.value("params", json::object());

            if (id.is_null()) {
                // Notification
                if (method == "notifications/cancelled") {
                    handleCancelNotification(params);
                }
                continue;
            }

            if (method == "initialize") {
                json result = {
                    {"protocolVersion", "2024-11-05"},
                    {"capabilities", {{"tools", json::object()}}},
                    {"serverInfo", {{"name", "jcode-msys2-bash"}, {"version", "0.2.0"}}}
                };
                sendJson(makeResult(id, result));
            } else if (method == "tools/list") {
                sendJson(makeResult(id, json{{"tools", json::array({buildToolSchema()})}}));
            } else if (method == "tools/call") {
                handleToolCallAsync(id, params, cfg);
            } else if (method == "ping") {
                sendJson(makeResult(id, json::object()));
            } else {
                sendJson(makeError(id, -32601, "Method not found: " + method));
            }
        } catch (const std::exception& e) {
            json errId = (msg.is_object() && msg.contains("id")) ? msg["id"] : json();
            sendJson(makeError(errId, -32600, std::string("Invalid Request: ") + e.what()));
        }
    }
    return 0;
}
