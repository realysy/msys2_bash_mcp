#pragma once

// ===================== escapeArg =====================

TEST(escapeArg_empty) {
    CHECK(escapeArg(L"") == L"\"\"");
}

TEST(escapeArg_plain) {
    CHECK(escapeArg(L"abc") == L"\"abc\"");
}

TEST(escapeArg_spaces) {
    CHECK(escapeArg(L"echo hello world") == L"\"echo hello world\"");
}

TEST(escapeArg_embedded_quote) {
    // a"b -> "a\"b"
    CHECK(escapeArg(L"a\"b") == L"\"a\\\"b\"");
}

TEST(escapeArg_backslash_before_quote) {
    // a\"b -> "a\\\"b"
    CHECK(escapeArg(L"a\\\"b") == L"\"a\\\\\\\"b\"");
}

TEST(escapeArg_double_backslash_before_quote) {
    // a\\"b -> "a\\\\\"b"
    CHECK(escapeArg(L"a\\\\\"b") == L"\"a\\\\\\\\\\\"b\"");
}

TEST(escapeArg_trailing_backslashes) {
    // a\ -> "a\\"
    CHECK(escapeArg(L"a\\") == L"\"a\\\\\"");
    // a\\ -> "a\\\\"
    CHECK(escapeArg(L"a\\\\") == L"\"a\\\\\\\\\"");
}

TEST(escapeArg_backslashes_not_before_quote) {
    // a\b -> "a\b"
    CHECK(escapeArg(L"a\\b") == L"\"a\\b\"");
}

TEST(escapeArg_backslash_then_space) {
    // a\ b -> "a\ b"
    CHECK(escapeArg(L"a\\ b") == L"\"a\\ b\"");
}
