#pragma once

#include <stdexcept>
#include <string>
#include <vector>

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct TestCase {
    const char* name;
    void (*fn)();
};

// Single shared registry across all test translation units (inline variable).
inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, void (*fn)()) {
        registry().push_back({name, fn});
    }
};

#define TEST(name)                                                   \
    static void test_##name();                                       \
    static Registrar reg_##name(#name, test_##name);                 \
    static void test_##name()

#define CHECK(cond)                                                  \
    do {                                                             \
        if (!(cond)) {                                               \
            throw TestFailure(std::string(__FILE__) + ":" +          \
                              std::to_string(__LINE__) +             \
                              ": CHECK failed: " #cond);             \
        }                                                            \
    } while (0)

#define CHECK_MSG(cond, msg)                                         \
    do {                                                             \
        if (!(cond)) {                                               \
            throw TestFailure(std::string(__FILE__) + ":" +          \
                              std::to_string(__LINE__) +             \
                              ": CHECK failed: " #cond " (" +        \
                              std::string(msg) + ")");               \
        }                                                            \
    } while (0)
