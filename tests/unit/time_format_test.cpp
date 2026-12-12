#include "core/time_format.h"

#include "test.h"

using namespace sill;

TEST(SecondsLeaveTheTimeFormat) {
  CHECK(WithoutSeconds("%H:%M:%S") == "%H:%M");
  CHECK(WithoutSeconds("%T") == "%H:%M");
  CHECK(WithoutSeconds("%r") == "%I:%M %p");
  CHECK(WithoutSeconds("%l.%M.%S %p") == "%l.%M %p");
  CHECK(WithoutSeconds("%I:%M:%S %p") == "%I:%M %p");
}

TEST(FormatWithoutSecondsStaysAsItIs) {
  CHECK(WithoutSeconds("%H:%M") == "%H:%M");
  CHECK(WithoutSeconds("").empty());
  CHECK(WithoutSeconds("100%") == "100%");
}
