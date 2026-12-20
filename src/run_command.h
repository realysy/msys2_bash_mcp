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

// ===================== Command execution =====================

struct RunResult {
    std::string stdoutText;
    std::string stderrText;
    std::string combinedText; // stdout + stderr in arrival order
    ProgressInfo progress;
    int exitCode = -1;
    bool timedOut = false;
    bool wasCancelled = false;
    bool blockedByGate = false;
    std::string error; // non-empty => could not even start / setup failed
};

static std::string runCommandCurrentDirUtf8() {
    wchar_t* buf = (wchar_t*)std::malloc(MAX_PATH * sizeof(wchar_t));
    if (!buf) return "";
    DWORD len = GetCurrentDirectoryW(MAX_PATH, buf);
    std::string out;
    if (len > 2 && len < MAX_PATH) {
        out = wideToUtf8(std::wstring(buf, len));
    }
    std::free(buf);
    return out;
}

static RunResult runCommand(
    const ServerConfig& cfg,
    const std::string& command,
    const std::string& cwd,
    int timeoutMs,
    size_t maxOutputBytes,
    std::atomic<bool>& cancelled,
    const std::string& justification = "")
{
    RunResult result;

    {
        std::string denied;
        if (isCommandDenied(cfg.denyRules, command, denied)) {
            result.error = denied;
            return result;
        }
    }

    // Built-in destructive-command gate: catastrofic targets are denied,
    // out-of-tree destructive operations require a substantive justification.
    {
        std::string gateCwd = cwd.empty() ? runCommandCurrentDirUtf8() : cwd;
        GateDecision dec = gateCommandRisk(command, justification, gateCwd);
        if (dec.out != GateAllow) {
            result.blockedByGate = true;
            result.error = dec.text;
            return result;
        }
    }

    if (cancelled.load(std::memory_order_relaxed)) {
        result.wasCancelled = true;
        return result;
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
        {L"GIT_TERMINAL_PROMPT", L"0"},
        {L"GIT_ASKPASS", L"true"},
        {L"SSH_ASKPASS_REQUIRE", L"never"},
        {L"GCM_INTERACTIVE", L"never"},
        {L"DEBIAN_FRONTEND", L"noninteractive"},
        {L"PAGER", L"cat"},
        {L"GIT_PAGER", L"cat"},
        {L"SYSTEMD_PAGER", L""},
        {L"NPM_CONFIG_YES", L"true"},
        {L"PIP_NO_INPUT", L"1"},
    }, {L"SSH_ASKPASS"});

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
    MergedOutput merget(maxOutputBytes);
    ProgressSink progressSink;

    std::thread outThread([hOutRead, &outBuf, &merget, &progressSink]() {
        readPipeToBuffer(hOutRead, outBuf, &progressSink, &merget, false);
    });
    std::thread errThread([hErrRead, &errBuf, &merget, &progressSink]() {
        readPipeToBuffer(hErrRead, errBuf, &progressSink, &merget, true);
    });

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
    result.combinedText = merget.finalize();
    result.progress = progressSink.snapshot();
    return result;
}

#endif
