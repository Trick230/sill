#include "test.h"

int main() {
  for (const auto& test : sill::test::Cases()) test.run();
  std::printf("%zu tests, %d failed checks\n", sill::test::Cases().size(), sill::test::Failures());
  return sill::test::Failures() == 0 ? 0 : 1;
}
