// What the field offers while the user types, from the pages visited and kept.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/history.h"

namespace sill {

struct Suggestion {
  std::wstring url;
  std::wstring title;
};

class SuggestionSource {
 public:
  SuggestionSource(const std::vector<Visit>& visits, const std::vector<Visit>& bookmarks,
                   int64_t now);

  // The best ones first. Every word of the text has to be in the address or the title.
  std::vector<Suggestion> Find(std::wstring_view text, size_t limit) const;

 private:
  struct Place {
    std::wstring url;
    std::wstring title;
    std::wstring address;  // lower case, without the scheme and "www."
    std::wstring words;    // the title in lower case
    int weight = 0;        // how often and how lately
    int64_t last = 0;
  };
  std::vector<Place> places_;
};

}  // namespace sill
