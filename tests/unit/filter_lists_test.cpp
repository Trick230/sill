#include "core/filter_lists.h"

#include <algorithm>

#include "test.h"

using namespace sill;

namespace {

std::string Ids(std::string_view chosen, std::string_view language) {
  std::string out;
  for (const FilterList* list : ChosenLists(chosen, language)) out += std::string(list->id) + ' ';
  return out;
}

}  // namespace

TEST(FilterListsOfTheStart) {
  const std::string start = Ids("", "");
  CHECK(start.starts_with("easylist easyprivacy peter-lowe ubo-filters "));
  CHECK(start.find("ubo-cookies") == std::string::npos && start.find("DEU-0") == std::string::npos);
  // Those of the language come with them.
  CHECK(Ids("", "de").find("DEU-0 ") != std::string::npos);
  CHECK(Ids("", "pt").find("spa-1 ") != std::string::npos);
  CHECK(Ids("", "pt").find("spa-0 ") == std::string::npos);
}

TEST(FilterListsChosen) {
  CHECK(Ids("easyprivacy,DEU-0,unknown", "") == "easyprivacy DEU-0 ");
  CHECK(Ids("-", "de").empty());
}

TEST(FilterListsToggled) {
  // The first change writes every list, so the start no longer decides.
  const std::string chosen = ToggleList("", "de", "ubo-cookies");
  CHECK(chosen.find("easylist,") == 0 && chosen.find("ubo-cookies") != std::string::npos &&
        chosen.find("DEU-0") != std::string::npos);
  CHECK(ToggleList(chosen, "de", "ubo-cookies").find("ubo-cookies") == std::string::npos);
  CHECK(ToggleList("easylist", "", "easylist") == "-");
  CHECK(ToggleList("easylist", "", "not-a-list") == "easylist");
}

TEST(FilterListsAreSafeInRules) {
  for (const FilterList& list : FilterLists()) {
    CHECK(std::wstring_view(list.url).starts_with(L"https://"));
    CHECK(!list.id.empty() && list.id.find(',') == std::string_view::npos);
  }
}
