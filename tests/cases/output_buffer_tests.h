#pragma once

// ===================== OutputBuffer =====================

TEST(outputBuffer_no_truncation) {
    OutputBuffer buf(64);
    const std::string data = "hello world";
    buf.append(data.data(), data.size());
    CHECK(!buf.truncated);
    CHECK(buf.totalBytes == data.size());
    CHECK(buf.finalize() == data);
}

TEST(outputBuffer_exact_limit_no_marker) {
    OutputBuffer buf(10);
    const std::string data = "0123456789";
    buf.append(data.data(), data.size());
    CHECK(!buf.truncated);
    CHECK(buf.finalize() == data);
}

TEST(outputBuffer_truncates_middle_keeps_head_and_tail) {
    OutputBuffer buf(10);
    const std::string data = "0123456789ABCDEF"; // 16 bytes
    buf.append(data.data(), data.size());
    CHECK(buf.truncated);
    CHECK(buf.totalBytes == 16);
    CHECK(buf.head == "01234");
    const std::string expected =
        "01234\n--- truncated 6 bytes ---\nBCDEF";
    CHECK(buf.finalize() == expected);
}

TEST(outputBuffer_multiple_appends) {
    OutputBuffer buf(10);
    const std::string a = "01234";
    const std::string b = "56789";
    const std::string c = "ABCDE";
    buf.append(a.data(), a.size());
    CHECK(!buf.truncated);
    buf.append(b.data(), b.size());
    CHECK(!buf.truncated);
    buf.append(c.data(), c.size());
    CHECK(buf.truncated);
    CHECK(buf.totalBytes == 15);
    CHECK(buf.finalize() == "01234\n--- truncated 5 bytes ---\nABCDE");
}

TEST(outputBuffer_chunked_byte_by_byte) {
    OutputBuffer buf(6);
    const std::string data = "abcdefghij"; // 10 bytes
    for (char ch : data) buf.append(&ch, 1);
    CHECK(buf.truncated);
    CHECK(buf.totalBytes == 10);
    // headLimit=3, tailLimit=3 -> head "abc", tail "hij", omitted 4.
    CHECK(buf.finalize() == "abc\n--- truncated 4 bytes ---\nhij");
}

TEST(outputBuffer_zero_limit_is_safe) {
    OutputBuffer buf(0);
    const std::string data = "abc";
    buf.append(data.data(), data.size());
    CHECK(buf.truncated);
    CHECK(buf.totalBytes == 3);
    CHECK(buf.finalize() == "\n--- truncated 3 bytes ---\n");
}

TEST(outputBuffer_utf8_tail_trim_keeps_complete_sequence) {
    std::string s = "ab";
    s.push_back((char)0xE4);
    s.push_back((char)0xB8);
    s.push_back((char)0xAD);
    CHECK(s.size() == 5);
    trimTrailingIncompleteUtf8(s);
    CHECK(s.size() == 5);
}

TEST(outputBuffer_utf8_tail_trim_drops_incomplete_sequence) {
    std::string s = "ab";
    s.push_back((char)0xE4);
    s.push_back((char)0xB8);
    trimTrailingIncompleteUtf8(s);
    CHECK(s == "ab");
}

TEST(outputBuffer_does_not_cut_utf8_in_middle) {
    std::string data = "0123";
    data.push_back((char)0xE4);
    data.push_back((char)0xB8);
    data.push_back((char)0xAD);
    data += "abcdefghij";
    OutputBuffer buf(10);
    buf.append(data.data(), data.size());
    const std::string out = buf.finalize();
    CHECK(out == "0123\n--- truncated 8 bytes ---\nfghij");
}
