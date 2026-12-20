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

// ===================== Small string helpers =====================

static char riskLowerChar(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static std::string riskBaseName(const std::string& word);

static std::string riskLower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(riskLowerChar(c));
    return out;
}

static std::string riskTrim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (unsigned char)s[b] <= ' ') ++b;
    while (e > b && (unsigned char)s[e - 1] <= ' ') --e;
    return s.substr(b, e - b);
}

static bool riskStartsWith(const std::string& s, const char* prefix) {
    size_t i = 0;
    while (prefix[i]) {
        if (i >= s.size() || riskLowerChar(s[i]) != prefix[i]) return false;
        ++i;
    }
    return true;
}

static bool riskEquals(const std::string& s, const char* lit) {
    size_t n = 0;
    while (lit[n]) ++n;
    if (s.size() != n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (riskLowerChar(s[i]) != lit[i]) return false;
    }
    return true;
}

static bool riskContains(const std::string& s, const char* sub) {
    size_t nl = 0;
    while (sub[nl]) ++nl;
    if (nl == 0) return true;
    if (s.size() < nl) return false;
    for (size_t i = 0; i + nl <= s.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nl; ++j) {
            if (riskLowerChar(s[i + j]) != sub[j]) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

static std::string riskEnvLower(const char* name) {
    if (const char* v = std::getenv(name)) {
        return riskLower(std::string(v));
    }
    return "";
}

// ===================== Path normalization =====================

// Normalize a path leg to lowercase, forward slashes, collapsed duplicate
// slashes and resolved `.` / `..` segments.
static std::string riskNormalizePath(const std::string& raw) {
    std::string s = riskLower(riskTrim(raw));
    if (s.empty()) return "";

    // Convert backslashes.
    for (auto& c : s) {
        if (c == '\\') c = '/';
    }

    std::string prefix;
    size_t start = 0;
    if (s.size() >= 3 && s[0] == '/' && s[2] == '/' &&
        ((s[1] >= 'a' && s[1] <= 'z') || (s[1] >= 'A' && s[1] <= 'Z'))) {
        // MSYS2-style drive path: /d/mycode -> d:/mycode.
        prefix.push_back(riskLowerChar(s[1]));
        prefix += ":/";
        start = 3;
    } else if (s.size() == 2 && s[0] == '/' &&
               ((s[1] >= 'a' && s[1] <= 'z') || (s[1] >= 'A' && s[1] <= 'Z'))) {
        prefix.push_back(riskLowerChar(s[1]));
        prefix.push_back(':');
        prefix.push_back('/');
        start = 2;
    } else if (s.size() >= 2 && s[1] == ':' && s[0] >= 'a' && s[0] <= 'z') {
        prefix.push_back(s[0]);
        prefix.push_back(':');
        start = 2;
        if (start >= s.size() || s[start] != '/') {
            prefix.push_back('/');
        } else {
            ++start;
        }
    } else if (s[0] == '/') {
        prefix.push_back('/');
        while (start < s.size() && s[start] == '/') ++start;
    }

    std::vector<std::string> parts;
    size_t i = start;
    while (i <= s.size()) {
        size_t j = i;
        while (j < s.size() && s[j] != '/') ++j;
        std::string seg = s.substr(i, j - i);
        if (seg.empty() || seg == ".") {
            // skip
        } else if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else {
            parts.push_back(seg);
        }
        if (j >= s.size()) break;
        i = j + 1;
    }

    std::string out = prefix;
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k > 0 || out.empty() || out.back() != '/') {
            if (!out.empty() && out.back() != '/') out.push_back('/');
        }
        out += parts[k];
    }
    if (out.empty()) {
        if (!prefix.empty()) return prefix;
        return "";
    }
    // Keep a root slash for absolute POSIX paths.
    if (prefix == "/" && !parts.empty()) {
        std::string rooted = "/";
        for (size_t k = 0; k < parts.size(); ++k) {
            if (k > 0) rooted.push_back('/');
            rooted += parts[k];
        }
        return rooted;
    }
    return out;
}

static bool riskIsRelative(const std::string& raw) {
    std::string s = riskTrim(raw);
    if (s.empty()) return true;
    if (s[0] == '/' || s[0] == '\\') return false;
    if (s.size() >= 2 && s[1] == ':') return false;
    return true;
}

static std::string riskExpandVars(const std::string& raw);

static std::string riskResolveTarget(const std::string& raw, const std::string& cwd) {
    std::string expanded = riskExpandVars(raw);
    if (expanded.empty()) return "";
    if (riskIsRelative(expanded)) {
        if (cwd.empty()) return riskNormalizePath(expanded);
        std::string joined = cwd;
        joined.push_back('/');
        joined += expanded;
        return riskNormalizePath(joined);
    }
    return riskNormalizePath(expanded);
}

static void riskReplacePrefix(std::string& s, const std::string& prefix, const std::string& value) {
    if (!s.empty() && prefix.size() <= s.size() && s.substr(0, prefix.size()) == prefix) {
        std::string rest = s.substr(prefix.size());
        s = value + rest;
    }
}

static std::string riskExpandVars(const std::string& raw) {
    std::string s = riskLower(raw);
    const std::string home = riskEnvLower("USERPROFILE").empty()
                                 ? riskEnvLower("HOME")
                                 : riskEnvLower("USERPROFILE");
    const std::string tmp1 = riskEnvLower("TMPDIR");
    const std::string tmp2 = riskEnvLower("TEMP");
    const std::string tmp3 = riskEnvLower("TMP");
    const std::string tmp4 = riskEnvLower("TEMP_DIR");
    const std::string tmp5 = riskEnvLower("JCODE_SCRATCH_DIR");
    const std::string sysroot = riskEnvLower("SystemRoot");
    const std::string windir = riskEnvLower("WINDIR");

    // Expand leading `~`.
    if (!home.empty() && s.size() >= 1 && s[0] == '~' &&
        (s.size() == 1 || s[1] == '/')) {
        std::string rest = s.substr(1);
        s = home + rest;
    }

    // Handle both $VAR and ${VAR}, and %VAR%.
    const char* names[] = {
        "userprofile", "home", "tmpdir", "temp", "tmp", "temp_dir",
        "jcode_scratch_dir", "systemroot", "windir"
    };
    const std::string values[] = {
        home, home, tmp1, tmp2, tmp3, tmp4, tmp5, sysroot, windir
    };
    for (size_t n = 0; n < 9; ++n) {
        if (values[n].empty()) continue;
        const char* name = names[n];
        std::string var = "$";
        var += name;
        riskReplacePrefix(s, var, values[n]);
        std::string braced = "${";
        braced += name;
        braced.push_back('}');
        riskReplacePrefix(s, braced, values[n]);
        std::string percent = "%";
        percent += name;
        percent.push_back('%');
        riskReplacePrefix(s, percent, values[n]);
    }
    return s;
}

static bool riskTargetHasUnknownVar(const std::string& raw) {
    const std::string expanded = riskExpandVars(riskTrim(raw));
    for (char c : expanded) {
        if (c == '$' || c == '%' || c == '~') return true;
    }
    return false;
}

// ===================== Catastrophic classification =====================

static bool riskIsCredentialPath(const std::string& normPath) {
    const char* creds[] = {
        "/.ssh", "/.gnupg", "/.aws", "/.config/git", "/.gitconfig",
        "/.netrc", "/.bash_history", "/.profile", "/appdata/",
        "/cooki", "/passwor"
    };
    for (size_t i = 0; i < 11; ++i) {
        const char* c = creds[i];
        if (riskContains(normPath, c)) return true;
    }
    return false;
}

static bool riskIsSystemPath(const std::string& normPath) {
    // Any drive root like "c:/".
    if (normPath.size() == 3 && normPath[1] == ':' && normPath[2] == '/' &&
        normPath[0] >= 'a' && normPath[0] <= 'z') {
        return true;
    }
    if (normPath == "/") return true;
    if (normPath == "/*") return true;
    if (normPath.size() == 2 && normPath[1] == ':') return true;
    if (normPath == "/home" || normPath == "/home/*" ||
        normPath == "c:/users" || normPath == "c:/users/*") return true;

    const char* roots[] = {
        "/etc", "/usr", "/bin", "/sbin", "/dev", "/boot", "/var",
        "/lib", "/prok", "/sys",
        "c:/windows", "c:/program files", "c:/program files (x86)",
        "c:/programdata"
    };
    for (size_t i = 0; i < 14; ++i) {
        const char* r = roots[i];
        if (riskEquals(normPath, r)) return true;
        std::string rr = r;
        rr.push_back('/');
        if (riskStartsWith(normPath, rr.c_str())) {
            if (riskEquals(normPath, "/dev/null") ||
                riskEquals(normPath, "/dev/stdout") ||
                riskEquals(normPath, "/dev/stderr") ||
                riskEquals(normPath, "/dev/stdin")) {
                continue;
            }
            return true;
        }
    }
    // A `/*` directly under a drive or POSIX root.
    if (normPath == "/*") return true;
    if (normPath.size() >= 4 && normPath[1] == ':' && normPath[2] == '/' &&
        normPath[3] == '*') return true;
    return false;
}

static std::string riskHomeDir() {
    std::string home = riskEnvLower("USERPROFILE").empty()
                           ? riskEnvLower("HOME")
                           : riskEnvLower("USERPROFILE");
    if (home.empty()) return "";
    return riskNormalizePath(home);
}

static bool riskIsCatastrophicTarget(const std::string& raw, const std::string& normCwd) {
    std::string target = riskResolveTarget(raw, normCwd);
    const std::string rawLower = riskLower(riskTrim(raw));
    const std::string home = riskHomeDir();
    if (home.empty()) {
        if (rawLower == "~" || rawLower == "$home" || rawLower == "${home}" ||
            rawLower == "%userprofile%" || riskStartsWith(rawLower, "~/") ||
            riskStartsWith(rawLower, "$home/") ||
            riskStartsWith(rawLower, "%userprofile%/")) {
            return true;
        }
    }
    if (target.empty()) return false;
    if (riskIsCredentialPath(target)) return true;
    if (riskIsSystemPath(target)) return true;
    if (!home.empty()) {
        if (target == home) return true;
        std::string homeStar = home;
        homeStar += "/*";
        if (target == homeStar) return true;
    }
    return false;
}

static bool riskIsInsideWorkingDir(const std::string& raw, const std::string& normCwd) {
    if (normCwd.empty()) return false;
    std::string target = riskResolveTarget(raw, normCwd);
    if (target == normCwd) return true;
    std::string prefix = normCwd;
    prefix.push_back('/');
    return riskStartsWith(target, prefix.c_str());
}

// ===================== Tokenization =====================

struct RiskSegment {
    std::vector<std::string> words;
    std::vector<std::string> writes;
};

static void riskFlushWord(RiskSegment& seg, std::string& word) {
    if (!word.empty()) {
        seg.words.push_back(word);
        word.clear();
    }
}

static bool riskIsAllDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

static bool riskReadWordAt(const std::string& cmd, size_t& pos, std::string& out) {
    out.clear();
    while (pos < cmd.size() && (cmd[pos] == ' ' || cmd[pos] == '\t')) ++pos;
    if (pos >= cmd.size()) return false;
    char quote = 0;
    while (pos < cmd.size()) {
        char c = cmd[pos];
        if (quote) {
            if (c == quote) {
                quote = 0;
                ++pos;
            } else if (c == '\\' && quote == '"' && pos + 1 < cmd.size()) {
                out.push_back(cmd[pos + 1]);
                pos += 2;
            } else {
                out.push_back(c);
                ++pos;
            }
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            ++pos;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == ';' || c == '|' || c == '&' || c == '<' || c == '>' ||
            c == '(' || c == ')') {
            break;
        }
        if (c == '\\' && pos + 1 < cmd.size()) {
            out.push_back(cmd[pos + 1]);
            pos += 2;
            continue;
        }
        out.push_back(c);
        ++pos;
    }
    return !out.empty();
}

// Strip here-doc payloads so examples such as a commit message containing
// `rm -rf /` do not trip the gate.
static std::string riskStripHereDocs(const std::string& cmd) {
    std::string out;
    std::string skipDelim;
    bool skipping = false;
    size_t pos = 0;
    while (pos <= cmd.size()) {
        size_t nl = cmd.find('\n', pos);
        size_t end = (nl == std::string::npos) ? cmd.size() : nl;
        std::string line = cmd.substr(pos, end - pos);
        std::string trimmed = riskTrim(line);
        if (skipping) {
            if (trimmed == skipDelim) {
                skipping = false;
            }
        } else {
            size_t hd = std::string::npos;
            for (size_t i = 0; i + 1 < line.size(); ++i) {
                if (line[i] == '<' && line[i + 1] == '<') { hd = i; break; }
            }
            if (hd != std::string::npos) {
                size_t d = hd + 2;
                while (d < line.size() && (line[d] == '-' || line[d] == ' ' || line[d] == '\t')) ++d;
                std::string del;
                char q = 0;
                while (d < line.size()) {
                    char c = line[d];
                    if (q) {
                        if (c == q) { q = 0; ++d; continue; }
                        del.push_back(c);
                        ++d;
                    } else if (c == '\'' || c == '"') {
                        q = c;
                        ++d;
                    } else if (c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&') {
                        break;
                    } else {
                        del.push_back(c);
                        ++d;
                    }
                }
                out += line;
                if (nl != std::string::npos) out.push_back('\n');
                if (!del.empty()) {
                    skipDelim = del;
                    skipping = true;
                }
            } else {
                out += line;
                if (nl != std::string::npos) out.push_back('\n');
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

static void riskTokenizeSegment(const std::string& cmd, size_t& pos, RiskSegment& seg) {
    std::string word;
    while (pos < cmd.size()) {
        char c = cmd[pos];

        if (c == '\'' || c == '"') {
            char quote = c;
            ++pos;
            while (pos < cmd.size()) {
                char q = cmd[pos];
                if (q == quote) {
                    ++pos;
                    break;
                }
                if (q == '\\' && quote == '"' && pos + 1 < cmd.size()) {
                    word.push_back(cmd[pos + 1]);
                    pos += 2;
                } else {
                    word.push_back(q);
                    ++pos;
                }
            }
            continue;
        }

        if (c == '\\' && pos + 1 < cmd.size()) {
            word.push_back(cmd[pos + 1]);
            pos += 2;
            continue;
        }

        // Redirections: `>`, `>>`, `2>`, `&>`, `2>&1`.
        bool redir = false;
        bool append = false;
        size_t rpos = pos;
        if (c == '>' || (c == '&' && pos + 1 < cmd.size() && cmd[pos + 1] == '>')) {
            redir = true;
            if (c == '&') ++rpos;
            if (rpos + 1 < cmd.size() && cmd[rpos + 1] == '>') {
                append = true;
                rpos += 2;
            } else {
                ++rpos;
            }
        } else if ((c >= '0' && c <= '9') && pos + 1 < cmd.size() &&
                   cmd[pos + 1] == '>') {
            redir = true;
            rpos = pos + 2;
            if (rpos < cmd.size() && cmd[rpos] == '>') {
                append = true;
                ++rpos;
            }
        }
        (void)append;
        if (redir) {
            // A fd number left in the word is not a real command argument.
            if (riskIsAllDigits(word)) word.clear();
            riskFlushWord(seg, word);
            while (rpos < cmd.size() && (cmd[rpos] == ' ' || cmd[rpos] == '\t')) ++rpos;
            bool dupFd = (rpos < cmd.size() && cmd[rpos] == '&');
            if (dupFd) ++rpos;
            std::string target;
            if (riskReadWordAt(cmd, rpos, target)) {
                if (!dupFd) seg.writes.push_back(target);
            }
            pos = rpos;
            continue;
        }

        // Input redirection: consume the target without recording a write.
        if (c == '<') {
            riskFlushWord(seg, word);
            ++pos;
            if (pos < cmd.size() && cmd[pos] == '<') ++pos;
            std::string target;
            riskReadWordAt(cmd, pos, target);
            continue;
        }

        if (c == ' ' || c == '\t') {
            riskFlushWord(seg, word);
            ++pos;
            continue;
        }

        if (c == '\n' || c == ';' || c == '|' || c == '&' || c == '(' || c == ')') {
            riskFlushWord(seg, word);
            ++pos;
            if ((c == '|' || c == '&') && pos < cmd.size() && cmd[pos] == c) ++pos;
            return;
        }

        word.push_back(c);
        ++pos;
    }
    riskFlushWord(seg, word);
}

static std::vector<RiskSegment> riskSplitSegments(const std::string& cmd) {
    std::vector<RiskSegment> out;
    size_t pos = 0;
    bool done = false;
    while (pos < cmd.size() && !done) {
        size_t before = pos;
        RiskSegment seg;
        riskTokenizeSegment(cmd, pos, seg);
        if (!seg.words.empty() || !seg.writes.empty()) out.push_back(seg);
        if (pos == before) ++pos;
        if (pos >= cmd.size()) done = true;
    }
    return out;
}

// ===================== Assessment =====================

enum RiskLevel { Allow, Confirm, Deny };

struct RiskAssessment {
    RiskLevel level = Allow;
    std::string reason;
};

static void riskRaise(RiskAssessment& a, RiskLevel level, const std::string& reason) {
    if ((int)level > (int)a.level) {
        a.level = level;
        a.reason = reason;
    }
}

static bool riskFlagIsRecursive(const std::string& raw) {
    std::string w = riskLower(raw);
    if (w == "--recursive" || w == "-r" || w == "-rf" || w == "-fr" ||
        w == "-rfd" || w == "-rfid") return true;
    if (w.size() >= 2 && w[0] == '-' && w[1] != '-') {
        for (size_t i = 1; i < w.size(); ++i) {
            if (w[i] == 'r') return true;
        }
    }
    if (w == "/s" || w == "-s") return true;
    return false;
}

static bool riskFlagLike(const std::string& w) {
    if (w.empty()) return false;
    if (w[0] == '-') return true;
    if (w[0] == '/' && w.size() <= 3) {
        // Windows flags like /s, /q, /a, /f, /p.
        if (w.size() != 2) return false;
        char c = riskLowerChar(w[1]);
        return c == 's' || c == 'q' || c == 'a' || c == 'f' || c == 'p';
    }
    return false;
}

static void riskAssessTarget(RiskAssessment& a, const std::string& target,
                             const std::string& normCwd, bool destructiveOp,
                             bool destructiveOnlyOutside, const char* what) {
    if (target.empty()) return;
    if (target[0] == '&') return;
    const std::string normT = riskNormalizePath(target);
    if (normT == "/dev/null" || normT == "/dev/stdout" ||
        normT == "/dev/stderr" || normT == "/dev/stdin") {
        return;
    }
    if (riskIsCatastrophicTarget(target, normCwd)) {
        riskRaise(a, Deny,
                  std::string("Destructive command targets a catastrophic path: ") +
                  target + ". This is blocked outright.");
        return;
    }
    if (riskTargetHasUnknownVar(target)) {
        if (destructiveOp) {
            riskRaise(a, Confirm,
                    std::string("Destructive command targets a path with an "
                                "unexpanded variable: ") + target +
                    ". Re-issue with `justification` explaining the target.");
        }
        return;
    }
    if (destructiveOp && destructiveOnlyOutside &&
        !riskIsInsideWorkingDir(target, normCwd)) {
        riskRaise(a, Confirm,
                  std::string(what) + " target is outside the working directory: " +
                  target + ". Re-issue with `justification` explaining which user "
                  "request it serves.");
    }
}

static bool riskIsDestructiveCommandName(const std::string& cmd) {
    return cmd == "rm" || cmd == "rmdir" || cmd == "del" || cmd == "erase" ||
           cmd == "truncate" || cmd == "shred" || cmd == "unlink";
}

static bool riskIsAlwaysDeniedCommand(const std::string& cmd) {
    return cmd == "format" || cmd == "mkfs" || cmd == "diskpart" ||
           cmd == "diskparted" || cmd == "bootcfg" || cmd == "chdsk" ||
           cmd == "fastfmt";
}

static bool riskWordIsAssignedVar(const std::string& w) {
    size_t eq = w.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    for (size_t i = 0; i < eq; ++i) {
        char c = w[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

static bool riskWordIsPrefixCommand(const std::string& w) {
    return w == "sudo" || w == "command" || w == "env" || w == "xarg" ||
           w == "nohup" || w == "time";
}

static void riskAssessCommand(const RiskSegment& seg, const std::string& normCwd,
                              RiskAssessment& a) {
    // Redirection targets first.
    for (size_t i = 0; i < seg.writes.size(); ++i) {
        riskAssessTarget(a, seg.writes[i], normCwd, true, true, "Write");
    }

    if (seg.words.empty()) return;

    size_t ci = 0;
    while (ci < seg.words.size()) {
        const auto& w = seg.words[ci];
        if (riskWordIsAssignedVar(w) || riskWordIsPrefixCommand(riskLower(w))) {
            ++ci;
            continue;
        }
        break;
    }
    if (ci >= seg.words.size()) return;
    const std::string cmd = riskLower(riskBaseName(seg.words[ci]));
    const size_t firstArg = ci + 1;

    if (riskIsAlwaysDeniedCommand(cmd)) {
        riskRaise(a, Deny,
                  "Destructive system command is blocked outright: " + cmd + ".");
        return;
    }

    if (riskIsDestructiveCommandName(cmd) || cmd == "chmod" || cmd == "chown" ||
        cmd == "mv" || cmd == "copy" || cmd == "cp") {
        const bool recursive = [&]() {
            for (size_t i = firstArg; i < seg.words.size(); ++i) {
                if (riskFlagIsRecursive(seg.words[i])) return true;
            }
            return false;
        }();
        const bool outsideRule = (cmd == "rm" || cmd == "rmdir" || cmd == "del" ||
                                  cmd == "erase" || cmd == "truncate" ||
                                  cmd == "shred" || cmd == "unlink" ||
                                  (recursive && (cmd == "chmod" || cmd == "chown")));
        std::vector<std::string> targets;
        for (size_t i = firstArg; i < seg.words.size(); ++i) {
            const auto& w = seg.words[i];
            if (riskFlagLike(w)) continue;
            // chmod/chown mode or owner is the first nonflag argument.
            if ((cmd == "chmod" || cmd == "chown") && targets.empty() && i == firstArg) {
                continue;
            }
            targets.push_back(w);
        }
        for (size_t i = 0; i < targets.size(); ++i) {
            riskAssessTarget(a, targets[i], normCwd,
                             true, outsideRule,
                             cmd == "rm" || cmd == "rmdir" ? "Destructive"
                                                           : "Destructive");
        }
        if ((cmd == "rm" || cmd == "rmdir" || cmd == "del") && recursive) {
            // Even targets inside the working directory are allowed; only
            // catastrofic or out-of-tree targets trip the gate above.
        }
        if (a.level == Deny) return;
    } else if (cmd == "find") {
        bool destructive = false;
        for (size_t i = firstArg; i < seg.words.size(); ++i) {
            const auto& w = riskLower(seg.words[i]);
            if (w == "-delete") destructive = true;
            if (w == "-exec" && i + 1 < seg.words.size()) {
                std::string next = riskLower(riskBaseName(seg.words[i + 1]));
                if (riskIsDestructiveCommandName(next)) destructive = true;
            }
        }
        if (destructive) {
            for (size_t i = firstArg; i < seg.words.size(); ++i) {
                const auto& w = seg.words[i];
                if (riskFlagLike(w) || w == "-delete" || w[0] == '(' || w[0] == '!') break;
                riskAssessTarget(a, w, normCwd, true, true, "Find");
            }
        }
    } else if (cmd == "dd") {
        for (size_t i = firstArg; i < seg.words.size(); ++i) {
            const auto& w = seg.words[i];
            if (riskStartsWith(w, "of=")) {
                riskAssessTarget(a, w.substr(3), normCwd, true, false, "dd");
            }
        }
    }

    // Also scan nested command substitutions roughly: split on '$(' and backticks
    // is intentionally not done; command chaining is covered by segments above.
}

static std::string riskBaseName(const std::string& word) {
    size_t last = std::string::npos;
    for (size_t i = 0; i < word.size(); ++i) {
        if (word[i] == '/' || word[i] == '\\') last = i;
    }
    if (last == std::string::npos) return word;
    return word.substr(last + 1);
}

static RiskAssessment assesRisk(const std::string& command,
                                const std::string& cwd) {
    RiskAssessment a;
    const std::string cleaned = riskStripHereDocs(command);
    const std::string normCwd = riskNormalizePath(cwd);
    std::vector<RiskSegment> segs = riskSplitSegments(cleaned);
    for (size_t i = 0; i < segs.size(); ++i) {
        riskAssessCommand(segs[i], normCwd, a);
        if (a.level == Deny) break;
    }
    return a;
}

// ===================== Gate with reflection =====================

enum GateOutcome { GateAllow, GateDeny, GateReflect };

struct GateDecision {
    GateOutcome out = GateAllow;
    std::string text;
};

static bool riskReflectionDisabled() {
    if (const char* v = std::getenv("MSYS2_BASH_DISABLE_REFLECTION")) {
        if (v[0] == '1' && v[1] == 0) return true;
    }
    if (const char* v = std::getenv("JCODE_DISABLE_BASH_REFLECTION")) {
        if (v[0] == '1' && v[1] == 0) return true;
    }
    return false;
}

static bool riskJustificationIsSubstantive(const std::string& justification,
                                           const std::string& command) {
    const std::string g = riskTrim(justification);
    if (g.size() < 12) return false;
    if (riskLower(g) == riskLower(riskTrim(command))) return false;
    return true;
}

static std::string riskReflectionPrompt(const RiskAssessment& a) {
    std::string out = "Destructive command held for justification.\n";
    if (!a.reason.empty()) {
        out += a.reason;
        out += "\n";
    }
    out += "Re-issue the same command with `justification` set to a substantive "
           "explanation of which user request it serves. Catastrophic targets "
           "remain blocked even with a justification.";
    return out;
}

static GateDecision gateCommandRisk(const std::string& command,
                                    const std::string& justification,
                                    const std::string& cwd) {
    GateDecision dec;
    RiskAssessment a = assesRisk(command, cwd);
    if (a.level == Allow) return dec;
    if (a.level == Deny) {
        dec.out = GateDeny;
        dec.text = "Blocked by destructive safety gate: " + a.reason;
        return dec;
    }
    // Confirm level.
    if (riskJustificationIsSubstantive(justification, command)) {
        return dec;
    }
    if (riskReflectionDisabled()) {
        return dec;
    }
    dec.out = GateReflect;
    dec.text = riskReflectionPrompt(a);
    return dec;
}

#endif
