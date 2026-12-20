add_executable(msys2_bash_mcp_tests test_main.cpp)

target_include_directories(msys2_bash_mcp_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/3rd
)

target_compile_definitions(msys2_bash_mcp_tests PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(msys2_bash_mcp_tests PRIVATE
    Threads::Threads
    msys2_bash_mcp_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(msys2_bash_mcp_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_test(NAME msys2_bash_mcp_tests COMMAND msys2_bash_mcp_tests)
