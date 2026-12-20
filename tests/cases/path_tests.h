#pragma once

// ===================== MSYS2 path translation =====================

TEST(msysPathToWindows_drive_paths) {
    CHECK(msysPathToWindows(L"/d/mycode") == L"D:\\mycode");
    CHECK(msysPathToWindows(L"/c/Users/me") == L"C:\\Users\\me");
    CHECK(msysPathToWindows(L"/e") == L"E:\\");
    CHECK(msysPathToWindows(L"/e/") == L"E:\\");
    CHECK(msysPathToWindows(L"/D/MyCode/Sub") == L"D:\\MyCode\\Sub");
}

TEST(msysPathToWindows_cygdrive_paths) {
    CHECK(msysPathToWindows(L"/cygdrive/d/mycode") == L"D:\\mycode");
    CHECK(msysPathToWindows(L"/cygdrive/c") == L"C:\\");
    CHECK(msysPathToWindows(L"/cygdrive/e/") == L"E:\\");
}

TEST(msysPathToWindows_leaves_other_paths_unchanged) {
    // Windows-style paths.
    CHECK(msysPathToWindows(L"D:\\mycode") == L"D:\\mycode");
    CHECK(msysPathToWindows(L"D:/mycode") == L"D:/mycode");
    CHECK(msysPathToWindows(L"\\\\server\\share") == L"\\\\server\\share");
    // Relative paths.
    CHECK(msysPathToWindows(L"sub/dir") == L"sub/dir");
    CHECK(msysPathToWindows(L"") == L"");
    // Non-drive POSIX paths are not guessed at.
    CHECK(msysPathToWindows(L"/usr/bin") == L"/usr/bin");
    CHECK(msysPathToWindows(L"/") == L"/");
    CHECK(msysPathToWindows(L"/dabc/foo") == L"/dabc/foo");
}
