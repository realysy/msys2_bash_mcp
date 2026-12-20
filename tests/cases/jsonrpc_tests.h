#pragma once

// ===================== JSON-RPC helpers =====================

TEST(toolName_accepts_raw_and_prefixed_aliases) {
    CHECK(isToolName("msys2_bash"));
    CHECK(isToolName("mcp__msys2__msys2_bash"));
    CHECK(!isToolName("other"));
    CHECK(!isToolName(""));
}

TEST(stringifyId_string_and_number) {
    CHECK(stringifyId(json("abc")) == "abc");
    CHECK(stringifyId(json(42)) == "42");
    CHECK(stringifyId(json(0)) == "0");
}

TEST(makeError_shape) {
    json e = makeError(json(1), -32601, "Method not found");
    CHECK(e["jsonrpc"] == "2.0");
    CHECK(e["id"] == 1);
    CHECK(e["error"]["code"] == -32601);
    CHECK(e["error"]["message"] == "Method not found");
}

TEST(makeResult_shape) {
    json r = makeResult(json("req-1"), json{{"ok", true}});
    CHECK(r["jsonrpc"] == "2.0");
    CHECK(r["id"] == "req-1");
    CHECK(r["result"]["ok"] == true);
}

TEST(toolSchema_shape) {
    json schema = buildToolSchema();
    CHECK(schema["name"] == "msys2_bash");
    CHECK(schema["description"].is_string());
    CHECK(!schema["description"].get<std::string>().empty());

    const json& input = schema["inputSchema"];
    CHECK(input["type"] == "object");
    CHECK(input["properties"].contains("command"));
    CHECK(input["properties"].contains("intent"));
    CHECK(input["properties"].contains("justification"));
    CHECK(input["properties"].contains("cwd"));
    CHECK(input["properties"].contains("timeout_ms"));
    CHECK(input["properties"].contains("max_output_bytes"));
    CHECK(input["properties"].contains("run_in_background"));
    CHECK(input["properties"].contains("notify"));
    CHECK(input["properties"].contains("wake"));
    CHECK(input["properties"].contains("stall_wake_seconds"));
    CHECK(input["properties"]["command"]["type"] == "string");
    CHECK(input["properties"]["timeout_ms"]["type"] == "integer");
    CHECK(input["properties"]["run_in_background"]["type"] == "boolean");
    CHECK(input["required"] == json::array({"command"}));
}

TEST(taskToolSchema_shape) {
    json schema = buildTaskToolSchema();
    CHECK(schema["name"] == "msys2_bash_task");
    CHECK(schema["description"].is_string());
    const json& input = schema["inputSchema"];
    CHECK(input["type"] == "object");
    CHECK(input["properties"].contains("action"));
    CHECK(input["properties"].contains("task_id"));
    CHECK(input["properties"].contains("timeout_ms"));
    CHECK(input["required"] == json::array({"action"}));
}

TEST(taskToolName_accepts_raw_and_prefixed_aliases) {
    CHECK(isTaskToolName("msys2_bash_task"));
    CHECK(isTaskToolName("mcp__msys2__msys2_bash_task"));
    CHECK(!isTaskToolName("msys2_bash"));
    CHECK(!isTaskToolName(""));
}

TEST(formatRunResult_non_zero_exit_is_not_a_tool_eror) {
    RunResult r;
    r.exitCode = 7;
    r.stdoutText = "oops";
    r.combinedText = "oops";
    ForamtedOut f = formatRunResult(r, "", 1000, "", false, 0);
    CHECK(f.text.find("oops") != std::string::npos);
    CHECK(f.text.find("[exit code: 7]") != std::string::npos);
    CHECK(!f.isError);
}

TEST(formatRunResult_promoted_message_carries_task_id) {
    ForamtedOut f = formatRunResult(RunResult(), "", 1000, "msys2-bash-9", true, 1234);
    CHECK(f.text.find("msys2-bash-9") != std::string::npos);
    CHECK(f.text.find("1234 ms") != std::string::npos);
    CHECK(!f.isError);
}
