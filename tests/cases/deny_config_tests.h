#pragma once

#include <cstdlib>

// ===================== Forbidden-command configuration =====================

static std::vector<DenyRule> makeRules(const json& arr, std::string& err) {
    std::vector<DenyRule> rules;
    err.clear();
    bool ok = appendDenyRulesFromJson(arr, rules, err);
    CHECK_MSG(ok, err);
    return rules;
}

TEST(denyRules_string_and_object_entries) {
    std::string err;
    auto rules = makeRules(json::array({
        "rm\\s+-rf",
        {{"pattern", "shutdown"}, {"message", "shutting down is blocked"}},
        {{"pattern", "Format-Volume"}, {"case_sensitive", true}}
    }), err);
    CHECK(rules.size() == 3);
    CHECK(rules[0].pattern == "rm\\s+-rf");
    CHECK(rules[1].message == "shutting down is blocked");
    CHECK(rules[2].pattern == "Format-Volume");
}

TEST(denyRules_literal_regex_is_matched) {
    // Backslashes are regex escapes, not double-escaped.
    std::string err;
    auto rules = makeRules(json::array({"rm\\s+-rf\\s+/"}), err);
    std::string reason;
    CHECK(isCommandDenied(rules, "rm -rf /", reason));
    CHECK(reason.find("Blocked by configuration") != std::string::npos);
    CHECK(!isCommandDenied(rules, "rm file.txt", reason));
}

TEST(denyRules_case_insensitive_by_default) {
    std::string err;
    auto rules = makeRules(json::array({"shutdown"}), err);
    std::string reason;
    CHECK(isCommandDenied(rules, "SHUTDOWN /s", reason));
    CHECK(isCommandDenied(rules, "shutdown /s", reason));
    CHECK(isCommandDenied(rules, "echo hi; Shutdown -r", reason));
}

TEST(denyRules_case_sensitive_option) {
    std::string err;
    auto rules = makeRules(json::array({
        {{"pattern", "Format-Volume"}, {"case_sensitive", true}}
    }), err);
    std::string reason;
    CHECK(isCommandDenied(rules, "Format-Volume D:", reason));
    CHECK(!isCommandDenied(rules, "format-volume d:", reason));
}

TEST(denyRules_custom_message_included) {
    std::string err;
    auto rules = makeRules(json::array({
        {{"pattern", "shutdown"}, {"message", "no shutdowns please"}}
    }), err);
    std::string reason;
    CHECK(isCommandDenied(rules, "shutdown /s", reason));
    CHECK(reason.find("no shutdowns please") != std::string::npos);
}

TEST(denyRules_invalid_entries_rejected) {
    std::string err;
    std::vector<DenyRule> rules;
    CHECK(!appendDenyRulesFromJson(json::array({"("}), rules, err));
    CHECK(err.find("invalid denied command pattern") != std::string::npos);

    err.clear();
    rules.clear();
    CHECK(!appendDenyRulesFromJson(json::array({42}), rules, err));
    CHECK(!err.empty());

    err.clear();
    rules.clear();
    CHECK(!appendDenyRulesFromJson(json::array({json::object()}), rules, err));
    CHECK(!err.empty());

    err.clear();
    rules.clear();
    CHECK(!appendDenyRulesFromJson(json{{"not", "array"}}, rules, err));
    CHECK(!err.empty());

    err.clear();
    rules.clear();
    CHECK(!appendDenyRulesFromJson(
        json::array({{{"pattern", "x"}, {"case_sensitive", "yes"}}}), rules, err));
    CHECK(!err.empty());
}

TEST(denyRules_env_json_array) {
    std::string err;
    std::vector<DenyRule> rules;
    CHECK(parseDenyRulesEnv("[\"rm -rf\", {\"pattern\": \"shutdown\"}]", rules, err));
    CHECK(rules.size() == 2);
    std::string reason;
    CHECK(isCommandDenied(rules, "Rm -Rf foo", reason));
    CHECK(isCommandDenied(rules, "shutdown", reason));
}

TEST(denyRules_env_newline_separated) {
    std::string err;
    std::vector<DenyRule> rules;
    CHECK(parseDenyRulesEnv("rm -rf\r\n\nshutdown\n", rules, err));
    CHECK(rules.size() == 2);
    std::string reason;
    CHECK(isCommandDenied(rules, "rm -rf /", reason));
    CHECK(isCommandDenied(rules, "shutdown /s", reason));
    CHECK(!isCommandDenied(rules, "ls", reason));
}

TEST(denyRules_env_empty_and_invalid) {
    std::string err;
    std::vector<DenyRule> rules;
    CHECK(parseDenyRulesEnv("  \n  ", rules, err));
    CHECK(rules.empty());
    err.clear();
    CHECK(!parseDenyRulesEnv("[\"(\"]", rules, err));
    CHECK(!err.empty());
}

TEST(readUtf8File_reads_file_and_strips_bom) {
    wchar_t tmpDir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    CHECK(n > 0 && n < MAX_PATH);
    wchar_t tmpFile[MAX_PATH];
    CHECK(GetTempFileNameW(tmpDir, L"ms2", 0, tmpFile) != 0);

    const std::string content = "\xEF\xBB\xBF{\"denied_commands\":[\"rm -rf\"]}";
    HANDLE h = CreateFileW(tmpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    BOOL wok = WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr);
    CloseHandle(h);
    if (!wok || written != content.size()) {
        DeleteFileW(tmpFile);
        throw TestFailure("failed to write temp config file");
    }

    std::string text, err;
    bool readOk = readUtf8File(tmpFile, text, err);
    DeleteFileW(tmpFile);
    CHECK_MSG(readOk, err);
    CHECK(text == "{\"denied_commands\":[\"rm -rf\"]}");

    std::string missingErr;
    std::string missingText;
    CHECK(!readUtf8File(L"Z:\\definitely\\missing\\msys2_config.json",
                        missingText, missingErr));
    CHECK(missingErr.find("cannot open config file") != std::string::npos);
}
