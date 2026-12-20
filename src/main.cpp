// msys2_bash_mcp
//
// A minimal MCP stdio server exposing `msys2_bash` (run commands in MSYS2
// bash on Windows) and `msys2_bash_task` (manage background tasks).
//
// Feature set:
//  - One bash process per tools/call, managed by a Windows Job Object so
//    timeouts and cancellation kill the entire process tree (cmake -> gcc ->
//    cc1plus, etc.).
//  - Concurrent tool calls: each request runs on its own std::thread; only
//    writes to stdout are serialized.
//  - notifications/cancelled support: cancelling a request sets a flag that
//    the runner loop polls; on cancellation the Job Object is terminated.
//  - Output truncation via max_output_bytes: head + tail are kept, the middle
//    is elided with a marker. Prevents huge cmake / ninja logs blowing up
//    the context window.


#include "common.h"
#include "utf8.h"
#include "version.h"
#include "env_block.h"
#include "output_buffer.h"
#include "config.h"
#include "run_command.h"
#include "jsonrpc.h"

// ===================== main =====================

int main() {
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);

    ServerConfig cfg;
    {
        std::string root = "E:\\msys2\\msys64";
        if (const char* env = std::getenv("MSYS2_ROOT")) root = env;
        cfg.msys2Root = utf8ToWide(root);

        std::string msys = "UCRT64";
        if (const char* env = std::getenv("MSYSTEM")) msys = env;
        cfg.msystem = msys;
    }
    {
        std::string err;
        if (!loadSecurityConfig(cfg, err)) {
            std::fprintf(stderr, "msys2_bash_mcp: configuration error: %s\n",
                         err.c_str());
            std::fflush(stderr);
            return 1;
        }
    }

    char buf[4096];
    std::string line;

    while (true) {
        // Read one line (LF-terminated; tolerate CRLF).
        line.clear();
        while (true) {
            if (!fgets(buf, sizeof(buf), stdin)) {
                if (line.empty()) {
                    std::unique_lock<std::mutex> lk(g_inflightMtx);
                    g_inflightCv.wait(lk, [] { return g_inflight == 0; });
                    return 0;
                }
                break;
            }
            line += buf;
            if (!line.empty() && line.back() == '\n') {
                line.pop_back();
                if (!line.empty() && line.back() == '\r') line.pop_back();
                break;
            }
        }
        if (line.empty()) continue;

        json msg;
        try {
            msg = json::parse(line);
        } catch (const std::exception&) {
            continue; // ignore malformed
        }

        try {
            const std::string method = msg.value("method", "");
            const json id = msg.contains("id") ? msg["id"] : json();
            const json params = msg.value("params", json::object());

            if (id.is_null()) {
                // Notification
                if (method == "notifications/cancelled") {
                    handleCancelNotification(params);
                }
                continue;
            }

            if (method == "initialize") {
                json result = {
                    {"protocolVersion", "2024-11-05"},
                    {"capabilities", {{"tools", json::object()}}},
                    {"serverInfo", {{"name", "jcode-msys2-bash"}, {"version", MSYS2_BASH_MCP_VERSION}}}
                };
                sendJson(makeResult(id, result));
            } else if (method == "tools/list") {
                sendJson(makeResult(id, json{{"tools", json::array({buildToolSchema(), buildTaskToolSchema()})}}));
            } else if (method == "tools/call") {
                handleToolCallAsync(id, params, cfg);
            } else if (method == "ping") {
                sendJson(makeResult(id, json::object()));
            } else {
                sendJson(makeError(id, -32601, "Method not found: " + method));
            }
        } catch (const std::exception& e) {
            json errId = (msg.is_object() && msg.contains("id")) ? msg["id"] : json();
            sendJson(makeError(errId, -32600, std::string("Invalid Request: ") + e.what()));
        }
    }
    return 0;
}
