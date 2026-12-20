// msys2_bash_mcp - server configuration, path mapping and denied-command filtering.

#pragma once

#ifndef MSYS2_BASH_MCP_CONFIG_H
#define MSYS2_BASH_MCP_CONFIG_H

#include "common.h"
#include "utf8.h"

struct DenyRule {
    std::string pattern;
    std::string message;
    std::regex regex;
};

struct ServerConfig {
    std::wstring msys2Root;
    std::string msystem;
    std::vector<DenyRule> denyRules;
};

bool fileExists(const std::wstring& path);
std::wstring msysPathToWindows(const std::wstring& path);
bool appendDenyRulesFromJson(const json& arr, std::vector<DenyRule>& out,
                             std::string& err);
bool parseDenyRulesEnv(const std::string& raw, std::vector<DenyRule>& out,
                       std::string& err);
bool readUtf8File(const std::wstring& path, std::string& out, std::string& err);
bool loadSecurityConfig(ServerConfig& cfg, std::string& err);
bool isCommandDenied(const std::vector<DenyRule>& rules,
                     const std::string& command, std::string& reason);

#endif
