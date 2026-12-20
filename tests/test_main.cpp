// msys2_bash_mcp test runner.
//
// The implementation lives in a single translation unit (src/main.cpp) with
// static helpers, so the runner includes it once with `main` renamed out of
// the way, then pulls in the categorized test files below.

#define main msys2_bash_server_main
#include "../src/main.cpp"
#undef main

#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "test_framework.h"

#include "cases/escape_arg_tests.h"
#include "cases/path_tests.h"
#include "cases/deny_config_tests.h"
#include "cases/unicode_tests.h"
#include "cases/output_buffer_tests.h"
#include "cases/env_block_tests.h"
#include "cases/jsonrpc_tests.h"
#include "cases/cancellation_tests.h"
#include "cases/run_command_tests.h"
#include "cases/run_command_p0_tests.h"
#include "cases/safety_gate_tests.h"
#include "cases/progress_tests.h"

int main() {
    int failed = 0;
    int passed = 0;
    for (const auto& t : registry()) {
        try {
            t.fn();
            std::printf("[PASS] %s\n", t.name);
            ++passed;
        } catch (const std::exception& e) {
            std::printf("[FAIL] %s\n       %s\n", t.name, e.what());
            ++failed;
        } catch (...) {
            std::printf("[FAIL] %s\n       unknown exception\n", t.name);
            ++failed;
        }
    }
    std::printf("\n%d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
