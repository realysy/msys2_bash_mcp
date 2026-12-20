cmake_minimum_required(VERSION 3.20)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/src/version.h MSYS2_BASH_MCP_VERSION_HEADER)
string(REGEX MATCH [[#define MSYS2_BASH_MCP_VERSION "([^"]+)"]] MSYS2_BASH_MCP_VERSION_MATCH "${MSYS2_BASH_MCP_VERSION_HEADER}")
set(MSYS2_BASH_MCP_VERSION ${CMAKE_MATCH_1})
project(msys2_bash_mcp VERSION ${MSYS2_BASH_MCP_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
    message(FATAL_ERROR "msys2_bash_mcp targets Windows only (CreateProcess / Job Object).")
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/3rd/nlohmann/json.hpp")
    message(FATAL_ERROR "Missing bundled dependency: 3rd/nlohmann/json.hpp")
endif()

find_package(Threads REQUIRED)

add_library(msys2_bash_mcp_core STATIC
    src/utf8.cpp
    src/env_block.cpp
    src/output_buffer.cpp
    src/config.cpp
    src/command_risk.cpp
    src/progress.cpp
    src/run_command.cpp
    src/jsonrpc.cpp
)

target_include_directories(msys2_bash_mcp_core PRIVATE
    3rd
    src
)

target_compile_definitions(msys2_bash_mcp_core PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(msys2_bash_mcp_core PRIVATE
    Threads::Threads
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(msys2_bash_mcp_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(msys2_bash_mcp src/main.cpp)

target_include_directories(msys2_bash_mcp PRIVATE
    3rd
    src
)

target_compile_definitions(msys2_bash_mcp PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(msys2_bash_mcp PRIVATE
    Threads::Threads
    msys2_bash_mcp_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(msys2_bash_mcp PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
