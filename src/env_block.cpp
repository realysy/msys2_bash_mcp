// msys2_bash_mcp - environment block construction for child processes.

#include "env_block.h"

static std::wstring envEntryNameUpper(const std::wstring& entry) {
    auto eq = entry.find(L'=');
    if (eq == std::wstring::npos) return upperW(entry);
    if (eq == 0) {
        auto eq2 = entry.find(L'=', 1);
        return upperW(eq2 != std::wstring::npos ? entry.substr(0, eq2) : entry);
    }
    return upperW(entry.substr(0, eq));
}

std::vector<wchar_t> buildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides,
    const std::vector<std::wstring>& removes)
{
    std::vector<wchar_t> block;

    std::unordered_map<std::wstring, std::wstring> valueByUpper;
    std::unordered_map<std::wstring, std::wstring> originalName;
    std::unordered_set<std::wstring> removeUpper;
    for (const auto& k : removes) removeUpper.insert(upperW(k));
    for (const auto& [k, v] : overrides) {
        std::wstring uk = upperW(k);
        valueByUpper[uk] = v;
        originalName[uk] = k;
    }
    std::unordered_set<std::wstring> applied;

    wchar_t* env = GetEnvironmentStringsW();
    if (env) {
        const wchar_t* p = env;
        while (*p) {
            std::wstring entry(p);
            auto eq = entry.find(L'=');
            if (eq != std::wstring::npos && eq > 0) {
                std::wstring name = entry.substr(0, eq);
                std::wstring uk = upperW(name);
                auto it = valueByUpper.find(uk);
                if (it != valueByUpper.end()) {
                    std::wstring newEntry = name + L"=" + it->second;
                    block.insert(block.end(), newEntry.begin(), newEntry.end());
                    block.push_back(L'\0');
                    applied.insert(uk);
                } else if (!removeUpper.count(uk)) {
                    block.insert(block.end(), entry.begin(), entry.end());
                    block.push_back(L'\0');
                }
            } else {
                block.insert(block.end(), entry.begin(), entry.end());
                block.push_back(L'\0');
            }
            p += entry.size() + 1;
        }
        FreeEnvironmentStringsW(env);
    }

    for (const auto& [uk, v] : valueByUpper) {
        if (applied.count(uk)) continue;
        std::wstring entry = originalName[uk] + L"=" + v;
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }

    {
        std::vector<std::wstring> entries;
        size_t i = 0;
        while (i < block.size() && block[i] != L'\0') {
            size_t start = i;
            while (i < block.size() && block[i] != L'\0') ++i;
            entries.emplace_back(block.begin() + (std::ptrdiff_t)start,
                                 block.begin() + (std::ptrdiff_t)i);
            ++i;
        }
        std::sort(entries.begin(), entries.end(),
                  [](const std::wstring& a, const std::wstring& b) {
                      return envEntryNameUpper(a) < envEntryNameUpper(b);
                  });
        block.clear();
        for (const auto& entry : entries) {
            block.insert(block.end(), entry.begin(), entry.end());
            block.push_back(L'\0');
        }
    }

    block.push_back(L'\0');
    return block;
}

std::vector<wchar_t> buildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides)
{
    return buildEnvBlock(overrides, {});
}
