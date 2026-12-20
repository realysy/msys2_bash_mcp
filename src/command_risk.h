// msys2_bash_mcp - deterministic destructive-command gate.
//
// A best-effort, tokenizer-based gate. Catastrophic targets (drive roots,
// system paths, home directories, credential stores, device nodes) are denied
// outright. Destructive operations outside the working directory are held for
// a substantive `justification`.

#pragma once

#ifndef MSYS2_BASH_MCP_COMMAND_RISK_H
#define MSYS2_BASH_MCP_COMMAND_RISK_H

#include "common.h"

enum GateOutcome { GateAllow, GateDeny, GateReflect };

struct GateDecision {
    GateOutcome out = GateAllow;
    std::string text;
};

GateDecision gateCommandRisk(const std::string& command,
                             const std::string& justification,
                             const std::string& cwd);

#endif
