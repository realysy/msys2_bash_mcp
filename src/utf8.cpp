// msys2_bash_mcp - UTF-8 / UTF-16 conversion and command-line escaping.

#include "utf8.h"

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), len);
    return w;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), len, nullptr, nullptr);
    return s;
}

std::wstring escapeArg(const std::wstring& s) {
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

std::wstring upperW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towupper(c);
    return s;
}
