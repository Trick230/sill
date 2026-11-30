// The pages the user keeps, in an order of their own. Few, so all of them stay in memory.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/history.h"

namespace sill {

class Bookmarks {
 public:
  // One per line, in the format of the history.
  static Bookmarks Decode(std::string_view data);
  std::string Encode() const { return EncodeHistory(items_); }

  const std::vector<Visit>& items() const { return items_; }
  bool Contains(std::wstring_view url) const;

  // Puts it last. False when the address is there already or is not one of the web.
  bool Add(Visit page);
  // False when it is not there or has that title already.
  bool Retitle(std::wstring_view url, std::wstring_view title);
  void Move(size_t from, size_t to);
  bool Remove(std::wstring_view url);  // false when it is not there

 private:
  std::vector<Visit> items_;
};

}  // namespace sill
