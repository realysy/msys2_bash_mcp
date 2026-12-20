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
    CHECK(input["properties"].contains("cwd"));
    CHECK(input["properties"].contains("timeout_ms"));
    CHECK(input["properties"].contains("max_output_bytes"));
    CHECK(input["properties"]["command"]["type"] == "string");
    CHECK(input["properties"]["timeout_ms"]["type"] == "integer");
    CHECK(input["required"] == json::array({"command"}));
}
