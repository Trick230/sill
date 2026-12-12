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

TEST(SecondsLeaveWithTheirWord) {
  CHECK(WithoutSeconds("%H時%M分%S秒") == "%H時%M分");
  CHECK(WithoutSeconds("%H时%M分%S秒") == "%H时%M分");
  CHECK(WithoutSeconds("%H시 %M분 %S초") == "%H시 %M분");
}

TEST(ModifiedConversionsAreOneUnit) {
  CHECK(WithoutSeconds("%OH:%OM:%OS") == "%OH:%OM");
  CHECK(WithoutSeconds("%EH:%EM:%ES %p") == "%EH:%EM %p");
  CHECK(WithoutSeconds("%OH:%OM") == "%OH:%OM");
}
