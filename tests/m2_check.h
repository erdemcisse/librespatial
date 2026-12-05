// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
// Shared PASS/FAIL report for the M2 tests. One executable per stage, so a
// failing stage names itself in ctest without any test-selection plumbing.
#include <cmath>
#include <cstdio>
#include <cstring>

namespace m2test {

inline int g_checks = 0;
inline int g_failures = 0;

inline void check(bool ok, const char* name, double measured, double limit) {
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%s %-52s measured %12.6f limit %10.6f\n", ok ? "PASS" : "FAIL", name, measured,
                limit);
}

inline void check_true(bool ok, const char* name, const char* detail) {
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%s %-52s %s\n", ok ? "PASS" : "FAIL", name, detail);
}

inline void check_text(const char* got, const char* want, const char* name) {
    const bool ok = got != nullptr && std::strcmp(got, want) == 0;
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%s %-52s got \"%s\" want \"%s\"\n", ok ? "PASS" : "FAIL", name,
                got ? got : "(null)", want);
}

inline int finish(const char* suite) {
    std::printf("== %s: %d checks, %d failed ==\n", suite, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

}  // namespace m2test
