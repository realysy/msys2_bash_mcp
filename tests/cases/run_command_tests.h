#pragma once

// ===================== runCommand error paths =====================

TEST(runCommand_missing_bash_reports_error) {
    ServerConfig cfg;
    cfg.msys2Root = L"Z:\\definitely\\not\\an\\msys2\\install";
    cfg.msystem = "UCRT64";
    std::atomic<bool> cancelled{false};
    RunResult r = runCommand(cfg, "echo hi", "", 1000, 1024, cancelled);
    CHECK(!r.error.empty());
    CHECK(r.error.find("bash.exe not found") != std::string::npos);
}

// ===================== Optional real MSYS2 integration =====================

static bool findRealBash(std::wstring& root) {
    std::vector<std::wstring> candidates;
    if (const char* env = std::getenv("MSYS2_ROOT")) {
        candidates.push_back(utf8ToWide(env));
    }
    candidates.push_back(L"E:\\msys2\\msys64");
    candidates.push_back(L"C:\\msys64");
    for (const auto& c : candidates) {
        if (fileExists(c + L"\\usr\\bin\\bash.exe")) {
            root = c;
            return true;
        }
    }
    return false;
}

TEST(runCommand_integration_bash) {
    std::wstring root;
    if (!findRealBash(root)) {
        std::printf("  [skip] MSYS2 bash not found\n");
        return;
    }
    ServerConfig cfg;
    cfg.msys2Root = root;
    cfg.msystem = "UCRT64";

    // Basic stdout + exit code 0.
    {
        std::atomic<bool> cancelled{false};
        RunResult r = runCommand(cfg, "printf 'hello-msys2'", "", 30000, 1 << 20, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(!r.timedOut);
        CHECK(!r.wasCancelled);
        CHECK(r.exitCode == 0);
        CHECK(r.stdoutText == "hello-msys2");
    }

    // stderr + nonzero exit code.
    {
        std::atomic<bool> cancelled{false};
        RunResult r = runCommand(cfg, "printf 'oops' >&2; exit 7", "", 30000, 1 << 20, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(r.exitCode == 7);
        CHECK(r.stderrText == "oops");
    }

    // Pre-set cancellation flag.
    {
        std::atomic<bool> cancelled{true};
        RunResult r = runCommand(cfg, "echo never", "", 30000, 1 << 20, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(r.wasCancelled);
    }

    // Timeout kills the process tree.
    {
        std::atomic<bool> cancelled{false};
        RunResult r = runCommand(cfg, "sleep 10", "", 500, 1 << 20, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(r.timedOut);
    }

    // Output truncation end to end.
    {
        std::atomic<bool> cancelled{false};
        RunResult r = runCommand(
            cfg, "printf '0123456789ABCDEF'", "", 30000, 10, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(r.stdoutText.find("--- truncated") != std::string::npos);
    }

    // cwd accepts MSYS2-style paths like /d/mycode/...
    {
        wchar_t curBuf[MAX_PATH];
        DWORD curLen = GetCurrentDirectoryW(MAX_PATH, curBuf);
        CHECK(curLen > 2 && curLen < MAX_PATH);
        std::wstring curW(curBuf, curLen);
        CHECK(curW.size() >= 2 && curW[1] == L':');
        std::wstring msysCwd = L"/";
        msysCwd.push_back((wchar_t)towlower(curW[0]));
        for (size_t i = 2; i < curW.size(); ++i) {
            msysCwd.push_back(curW[i] == L'\\' ? L'/' : curW[i]);
        }

        std::atomic<bool> cancelled{false};
        RunResult r = runCommand(cfg, "pwd -W", wideToUtf8(msysCwd),
                                 30000, 1 << 20, cancelled);
        CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
        CHECK(r.exitCode == 0);
        auto norm = [](std::string s) {
            for (auto& c : s) {
                if (c == '/') c = '\\';
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            }
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            return s;
        };
        CHECK_MSG(norm(r.stdoutText) == norm(wideToUtf8(curW)),
                  "cwd mismatch: " + r.stdoutText + " vs " + wideToUtf8(curW));
    }

    // Denied commands are rejected before bash is spawned.
    {
        ServerConfig denyCfg = cfg;
        std::string err;
        // Use a harmless command: if the filter regresses, the test still
        // fails on the missing "Blocked" error without touching the system.
        CHECK(appendDenyRulesFromJson(json::array({"echo should-not-run"}),
                                      denyCfg.denyRules, err));

        std::atomic<bool> cancelled{false};
        RunResult blocked = runCommand(denyCfg, "echo should-not-run",
                                       "", 30000, 1 << 20, cancelled);
        CHECK(blocked.error.find("Blocked by configuration") != std::string::npos);
        CHECK(blocked.stdoutText.empty());

        std::atomic<bool> cancelled2{false};
        RunResult allowed = runCommand(denyCfg, "echo allowed", "",
                                       30000, 1 << 20, cancelled2);
        CHECK_MSG(allowed.error.empty(), "runCommand error: " + allowed.error);
        CHECK(allowed.stdoutText == "allowed\n");
    }
}
