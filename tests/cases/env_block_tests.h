#pragma once

// ===================== buildEnvBlock =====================

// Parse a UTF-16 environment block into key/value pairs.
static std::vector<std::pair<std::wstring, std::wstring>>
parseEnvBlock(const std::vector<wchar_t>& block) {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    size_t i = 0;
    while (i < block.size() && block[i] != L'\0') {
        size_t start = i;
        while (i < block.size() && block[i] != L'\0') ++i;
        std::wstring entry(block.begin() + (std::ptrdiff_t)start,
                           block.begin() + (std::ptrdiff_t)i);
        auto eq = entry.find(L'=');
        if (eq != std::wstring::npos && eq > 0) {
            out.emplace_back(entry.substr(0, eq), entry.substr(eq + 1));
        }
        ++i; // skip NUL
    }
    return out;
}

static std::wstring findEnvValue(
    const std::vector<wchar_t>& block, const std::wstring& nameUpper) {
    for (const auto& [k, v] : parseEnvBlock(block)) {
        if (upperW(k) == nameUpper) return v;
    }
    return L"<missing>";
}

static size_t countEnvKey(
    const std::vector<wchar_t>& block, const std::wstring& nameUpper) {
    size_t n = 0;
    for (const auto& [k, v] : parseEnvBlock(block)) {
        (void)v;
        if (upperW(k) == nameUpper) ++n;
    }
    return n;
}

TEST(envBlock_overrides_existing_case_insensitively) {
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_OVERRIDE", L"old");
    auto block = buildEnvBlock({{L"msys2_bash_mcp_test_override", L"new"}});
    CHECK(findEnvValue(block, L"MSYS2_BASH_MCP_TEST_OVERRIDE") == L"new");
    CHECK(countEnvKey(block, L"MSYS2_BASH_MCP_TEST_OVERRIDE") == 1);
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_OVERRIDE", nullptr);
}

TEST(envBlock_adds_missing_variable) {
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_NEW", nullptr);
    auto block = buildEnvBlock({{L"MSYS2_BASH_MCP_TEST_NEW", L"value"}});
    CHECK(findEnvValue(block, L"MSYS2_BASH_MCP_TEST_NEW") == L"value");
    CHECK(countEnvKey(block, L"MSYS2_BASH_MCP_TEST_NEW") == 1);
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_NEW", nullptr);
}

TEST(envBlock_preserves_existing_variables) {
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_KEEP", L"keepme");
    auto block = buildEnvBlock({});
    CHECK(findEnvValue(block, L"MSYS2_BASH_MCP_TEST_KEEP") == L"keepme");
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_KEEP", nullptr);
}

TEST(envBlock_double_nul_terminated) {
    auto block = buildEnvBlock({});
    CHECK(block.size() >= 2);
    CHECK(block[block.size() - 1] == L'\0');
    CHECK(block[block.size() - 2] == L'\0');
}

TEST(envBlock_sorted_by_name) {
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_ZZZ", L"1");
    auto block = buildEnvBlock({{L"MSYS2_BASH_MCP_TEST_AAA", L"2"}});
    auto pairs = parseEnvBlock(block);
    for (size_t i = 1; i < pairs.size(); ++i) {
        CHECK(upperW(pairs[i - 1].first) <= upperW(pairs[i].first));
    }
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_ZZZ", nullptr);
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_AAA", nullptr);
}

TEST(envBlock_removes_variable_case_insensitively) {
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_REMOVE", L"bye");
    auto block = buildEnvBlock({}, {L"msys2_bash_mcp_test_remove"});
    CHECK(findEnvValue(block, L"MSYS2_BASH_MCP_TEST_REMOVE") == L"<missing>");
    SetEnvironmentVariableW(L"MSYS2_BASH_MCP_TEST_REMOVE", nullptr);
}
