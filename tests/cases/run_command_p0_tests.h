#pragma once

// ===================== runCommand P0/P1 behavior =====================

TEST(runCommand_gate_denies_catastrophic_before_bash) {
    ServerConfig cfg;
    cfg.msys2Root = L"Z:\\definitely\\not\\an\\msys2\\install";
    cfg.msystem = "UCRT64";
    std::atomic<bool> cancelled{false};
    RunResult r = runCommand(cfg, "rm -rf /", "", 1000, 1024, cancelled);
    CHECK(r.blockedByGate);
    CHECK(r.error.find("Blocked by destructive safety gate") != std::string::npos);
    CHECK(r.stdoutText.empty());
}

TEST(runCommand_gate_reflects_and_justification_allows) {
    ServerConfig cfg;
    cfg.msys2Root = L"Z:\\definitely\\not\\an\\msys2\\install";
    cfg.msystem = "UCRT64";
    std::atomic<bool> cancelled{false};
    RunResult reflected = runCommand(
        cfg, "rm -rf ../outside", "/d/mycode/proj", 1000, 1024, cancelled);
    CHECK(reflected.blockedByGate);
    CHECK(reflected.error.find("justification") != std::string::npos);

    std::atomic<bool> cancelled2{false};
    RunResult allowed = runCommand(
        cfg, "rm -rf ../outside", "/d/mycode/proj", 1000, 1024, cancelled2,
        "User asked to cleen the parent directory artifact");
    CHECK(!allowed.blockedByGate);
    CHECK(allowed.error.find("bash.exe not found") != std::string::npos);
}

TEST(runCommand_integration_non_interactive_env) {
    std::wstring root;
    if (!findRealBash(root)) {
        std::printf("  [skip] MSYS2 bash not found\n");
        return;
    }
    ServerConfig cfg;
    cfg.msys2Root = root;
    cfg.msystem = "UCRT64";
    SetEnvironmentVariableW(L"SSH_ASKPASS", L"secret");

    std::atomic<bool> cancelled{false};
    RunResult r = runCommand(
        cfg,
        "echo \"$PAGER|$GIT_TERMINAL_PROMPT|$SSH_ASKPASS|$GCM_INTERACTIVE\"",
        "", 30000, 1 << 20, cancelled);
    SetEnvironmentVariableW(L"SSH_ASKPASS", nullptr);

    CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
    CHECK_MSG(r.stdoutText == "cat|0||never\n",
              "env mismatch: " + r.stdoutText);
}

TEST(runCommand_integration_combines_stdout_and_stder_in_arrival_order) {
    std::wstring root;
    if (!findRealBash(root)) {
        std::printf("  [skip] MSYS2 bash not found\n");
        return;
    }
    ServerConfig cfg;
    cfg.msys2Root = root;
    cfg.msystem = "UCRT64";
    std::atomic<bool> cancelled{false};
    RunResult r = runCommand(
        cfg, "printf 'out1\\n'; printf 'err1\\n' >&2; printf 'out2\\n'",
        "", 30000, 1 << 20, cancelled);
    CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
    CHECK(r.combinedText.find("out1") != std::string::npos);
    CHECK(r.combinedText.find("err1") != std::string::npos);
    CHECK(r.combinedText.find("out2") != std::string::npos);
    CHECK(r.combinedText.find("[stderr]") != std::string::npos);
}

TEST(runCommand_integration_parses_progress_marker) {
    std::wstring root;
    if (!findRealBash(root)) {
        std::printf("  [skip] MSYS2 bash not found\n");
        return;
    }
    ServerConfig cfg;
    cfg.msys2Root = root;
    cfg.msystem = "UCRT64";
    std::atomic<bool> cancelled{false};
    RunResult r = runCommand(
        cfg, "printf 'JCODE_PROGRESS {\"percent\":65}\\n'",
        "", 30000, 1 << 20, cancelled);
    CHECK_MSG(r.error.empty(), "runCommand error: " + r.error);
    CHECK_MSG(r.progress.valid, "progress not parsed: " + r.stdoutText);
    CHECK(r.progress.percent == 65);
    CHECK(r.progress.fromMarker);
}

TEST(backgroundTask_runs_and_collects_result) {
    std::wstring root;
    if (!findRealBash(root)) {
        std::printf("  [skip] MSYS2 bash not found\n");
        return;
    }
    ServerConfig cfg;
    cfg.msys2Root = root;
    cfg.msystem = "UCRT64";
    auto task = startBakgroundTask(
        cfg, "printf 'bak-ok'", "", "test bak", "", 30000, 30000,
        1024, false, false, 0);
    CHECK(!task->id.empty());

    auto startTime = std::chrono::steady_clock::now();
    while (!taskDone(task)) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - startTime).count();
        if (elapsed > 10000) break;
        sleepBrief();
    }
    CHECK_MSG(taskDone(task), "background task did not finish");
    RunResult r = taskResultCopy(task);
    CHECK_MSG(r.error.empty(), "background error: " + r.error);
    CHECK(r.stdoutText == "bak-ok");
    {
        std::lock_guard<std::mutex> lk(g_tasksMutex);
        g_tasks.erase(task->id);
    }
}
