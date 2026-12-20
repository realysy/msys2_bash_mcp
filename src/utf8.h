// msys2_bash_mcp - UTF-8 / UTF-16 conversion and command-line escaping.

#pragma once

#ifndef MSYS2_BASH_MCP_UTF8_H
#define MSYS2_BASH_MCP_UTF8_H

#include "common.h"

std::wstring utf8ToWide(const std::string& s);
std::string wideToUtf8(const std::wstring& w);
std::wstring escapeArg(const std::wstring& s);
std::wstring upperW(std::wstring s);

#endif
