#include <cstring>

#include "test.h"

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int ran = 0;
  for (auto& c : dobtest::registry()) {
    if (filter && !std::strstr(c.name, filter)) continue;
    dobtest::current() = c.name;
    int before = dobtest::failures();
    c.fn();
    ran++;
    if (dobtest::failures() == before) std::printf("ok   %s\n", c.name);
  }
  std::printf("\n%d tests, %d checks, %d failures\n", ran, dobtest::checks(), dobtest::failures());
  return dobtest::failures() ? 1 : 0;
}
