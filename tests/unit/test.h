// Minimal unit-test framework (no dependencies).
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace dobtest {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& registry() {
  static std::vector<Case> r;
  return r;
}
inline int& failures() {
  static int f = 0;
  return f;
}
inline int& checks() {
  static int c = 0;
  return c;
}
inline const char*& current() {
  static const char* c = "";
  return c;
}

struct Registrar {
  Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

inline void fail(const char* file, int line, const std::string& msg) {
  failures()++;
  std::fprintf(stderr, "FAIL [%s] %s:%d: %s\n", current(), file, line, msg.c_str());
}

}  // namespace dobtest

#define DOB_CAT2(a, b) a##b
#define DOB_CAT(a, b) DOB_CAT2(a, b)
#define TEST(name)                                                                         \
  static void DOB_CAT(test_fn_, __LINE__)();                                               \
  static dobtest::Registrar DOB_CAT(test_reg_, __LINE__)(name, DOB_CAT(test_fn_, __LINE__)); \
  static void DOB_CAT(test_fn_, __LINE__)()

#define CHECK(cond)                                                    \
  do {                                                                 \
    dobtest::checks()++;                                               \
    if (!(cond)) dobtest::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
  } while (0)

#define CHECK_MSG(cond, msg)                                    \
  do {                                                          \
    dobtest::checks()++;                                        \
    if (!(cond)) dobtest::fail(__FILE__, __LINE__, (msg));      \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                                          \
  do {                                                                                                 \
    dobtest::checks()++;                                                                               \
    double _a = (a), _b = (b), _t = (tol);                                                             \
    if (!(std::fabs(_a - _b) <= _t)) {                                                                 \
      char _buf[256];                                                                                  \
      std::snprintf(_buf, sizeof(_buf), "%s = %.10g vs %s = %.10g (diff %.3g > %.3g)", #a, _a, #b, _b, \
                    std::fabs(_a - _b), _t);                                                           \
      dobtest::fail(__FILE__, __LINE__, _buf);                                                         \
    }                                                                                                  \
  } while (0)

#define CHECK_EQ_STR(a, b)                                                                     \
  do {                                                                                         \
    dobtest::checks()++;                                                                       \
    std::string _a = (a), _b = (b);                                                            \
    if (_a != _b) dobtest::fail(__FILE__, __LINE__, "\"" + _a + "\" != \"" + _b + "\"");        \
  } while (0)
