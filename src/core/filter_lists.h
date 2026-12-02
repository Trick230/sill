// The filter lists Sill knows, and which of them are in use.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct FilterList {
  std::string_view id;  // in the settings
  const wchar_t* url;
  const wchar_t* name;    // as shown
  const wchar_t* detail;  // what it is for, or the countries of a regional one
  bool on = false;        // when nothing was chosen
  std::string_view
      languages;  // of a regional one, as Windows names them ("de fr"); empty for others
};

std::span<const FilterList> FilterLists();

// The lists in use: those named in `chosen` (ids, between commas), or when it is empty those on by
// default and the regional ones of the language. The first one is the base the others need.
std::vector<const FilterList*> ChosenLists(std::string_view chosen, std::string_view language);

// `chosen` with one list turned on or off, every other one kept as it is now.
std::string ToggleList(std::string_view chosen, std::string_view language, std::string_view id);

bool IsRegional(const FilterList& list);

// A regional list for sites in this language.
bool ForLanguage(const FilterList& list, std::string_view language);

}  // namespace sill
