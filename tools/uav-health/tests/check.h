// CHECK for the test programs: assert() is switched off by the build type that is delivered, this is not.
#ifndef RK1_UAV_HEALTH_TESTS_CHECK_H
#define RK1_UAV_HEALTH_TESTS_CHECK_H

#include <cstdio>

inline int checks = 0;
inline int failures = 0;

#define CHECK(condition) check_that((condition), #condition, __FILE__, __LINE__)
// Compares numbers and shows both when they differ
#define CHECK_IS(actual, expected) \
    check_is(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __FILE__, __LINE__)

inline bool check_that(bool good, const char *text, const char *file, int line) {
    ++checks;
    if (!good) {
        ++failures;
        std::printf("  [UNEXPECTED] %s:%d: %s\n", file, line, text);
    }
    return good;
}

inline bool check_is(long long actual, long long expected, const char *text, const char *file, int line) {
    ++checks;
    if (actual != expected) {
        ++failures;
        std::printf("  [UNEXPECTED] %s:%d: %s is %lld, not %lld\n", file, line, text, actual, expected);
    }
    return actual == expected;
}

#endif
