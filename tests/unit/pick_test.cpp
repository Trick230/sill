#include "core/pick.h"

#include "test.h"

using namespace sill;

TEST(PickListIsRead) {
  const auto pick = ParsePick(L"list\n7\n1\n2\n30\n40\n2\n0 |One\ng|Group\n2d|Three|x\nnothing");
  CHECK(pick.has_value());
  CHECK(pick->turn == 7);
  CHECK(pick->x == 1);
  CHECK(pick->height == 40);
  CHECK(pick->selected == 2);
  CHECK(pick->options.size() == 3);
  CHECK(pick->options[0].index == 0 && pick->options[0].enabled);
  CHECK(pick->options[1].index == -1 && !pick->options[1].enabled);
  CHECK(pick->options[2].text == L"Three|x" && !pick->options[2].enabled);
}

TEST(PickOfAnotherKindIsRead) {
  const auto pick = ParsePick(L"date\n7\n1\n2\n3\n4\n2026-12-01\n2026-01-01\n");
  CHECK(pick.has_value());
  CHECK(pick->value == L"2026-12-01");
  CHECK(pick->min == L"2026-01-01");
  CHECK(pick->max.empty());
}

TEST(PickThatMakesNoSenseIsNot) {
  CHECK(!ParsePick(L""));
  CHECK(!ParsePick(L"other\n7\n1\n2\n3\n4"));
  CHECK(!ParsePick(L"list\n7\n1\n2\n3\n4\n0"));
  CHECK(!ParsePick(L"date\n7\n1\n2\n0\n4\nx"));
}
