// Small test harness: no dependency, one executable, non-zero exit on failure.
#pragma once

#include <cstdio>
#include <vector>

namespace sill::test {

struct Case {
  const char* name;
  void (*run)();
};

inline std::vector<Case>& Cases() {
  static std::vector<Case> cases;
  return cases;
}

inline int& Failures() {
  static int failures = 0;
  return failures;
}

struct Register {
  Register(const char* name, void (*run)()) { Cases().push_back({name, run}); }
};

}  // namespace sill::test

#define TEST(name)                                                \
  static void name();                                             \
  static const sill::test::Register register_##name(#name, name); \
  static void name()

#define CHECK(condition)                                                        \
  do {                                                                          \
    if (!(condition)) {                                                         \
      std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
      ++sill::test::Failures();                                                 \
    }                                                                           \
  } while (false)
