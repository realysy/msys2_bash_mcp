#pragma once

// ===================== UTF-8 / UTF-16 conversion =====================

TEST(unicode_empty) {
    CHECK(utf8ToWide("").empty());
    CHECK(wideToUtf8(L"").empty());
}

TEST(unicode_ascii_roundtrip) {
    const std::string s = "hello, world! 123";
    CHECK(wideToUtf8(utf8ToWide(s)) == s);
}

TEST(unicode_chinese_roundtrip) {
    const std::string s = "中文测试，路径 E:\\项目";
    CHECK(wideToUtf8(utf8ToWide(s)) == s);
}

TEST(unicode_emoji_roundtrip) {
    const std::string s = "ok ✅ 🚀";
    CHECK(wideToUtf8(utf8ToWide(s)) == s);
}

TEST(unicode_wide_length_matches_utf16) {
    // "中文" is 2 UTF-16 code units, 6 UTF-8 bytes.
    std::wstring w = utf8ToWide("中文");
    CHECK(w.size() == 2);
    CHECK(wideToUtf8(w).size() == 6);
}

// ===================== upperW =====================

TEST(upperW_basic) {
    CHECK(upperW(L"abcxyz") == L"ABCXYZ");
    CHECK(upperW(L"AbC123!") == L"ABC123!");
    CHECK(upperW(L"") == L"");
}
