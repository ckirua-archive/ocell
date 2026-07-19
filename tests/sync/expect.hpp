#pragma once

/// Shared lightweight expect harness for ocell sync tests.

#include <cstdio>

namespace ocell::sync::test {

inline int g_failures = 0;

inline void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_failures;
  }
}

[[nodiscard]] inline int failures() noexcept { return g_failures; }

}  // namespace ocell::sync::test
