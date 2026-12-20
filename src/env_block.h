// msys2_bash_mcp - environment block construction for child processes.

#pragma once

#ifndef MSYS2_BASH_MCP_ENV_BLOCK_H
#define MSYS2_BASH_MCP_ENV_BLOCK_H

#include "common.h"
#include "utf8.h"

std::vector<wchar_t> buildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides,
    const std::vector<std::wstring>& removes);

std::vector<wchar_t> buildEnvBlock(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides);

#endif
