#include "core/menu_item.h"

#include "test.h"

using namespace sill;

TEST(MenuHasNoLinesToSpare) {
  const auto line = MenuLine();
  MenuItem a;
  a.id = 1;
  a.children = {line, line};
  MenuItem b;
  b.id = 2;
  const auto items = TidyMenu({line, a, line, line, b, line});
  CHECK(items.size() == 3);
  CHECK(items[0].id == 1);
  CHECK(items[0].children.empty());
  CHECK(items[1].id == 0);
  CHECK(items[2].id == 2);
  CHECK(TidyMenu({line}).empty());
}

TEST(MenuLabelsArePlain) {
  CHECK(PlainLabel(L"Save &as...") == L"Save as...");
  CHECK(PlainLabel(L"A && B") == L"A & B");
  CHECK(PlainLabel(L"End&") == L"End");
}
