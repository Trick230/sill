#include "core/bookmarks.h"

#include <algorithm>
#include <utility>

namespace sill {

Bookmarks Bookmarks::Decode(std::string_view data) {
  Bookmarks out;
  if (data.starts_with("\xEF\xBB\xBF")) data.remove_prefix(3);
  std::string lines(data);
  if (!lines.ends_with('\n')) lines += '\n';  // edited by hand: the last one counts too
  for (Visit& page : DecodeHistory(lines)) {
    if (!out.Contains(page.url)) out.items_.push_back(std::move(page));
  }
  return out;
}

bool Bookmarks::Contains(std::wstring_view url) const {
  return std::ranges::find(items_, url, &Visit::url) != items_.end();
}

bool Bookmarks::Add(Visit page) {
  if (!IsWorthKeeping(page.url) || Contains(page.url)) return false;
  items_.insert(items_.begin(), std::move(page));
  return true;
}

bool Bookmarks::Retitle(std::wstring_view url, std::wstring_view title) {
  const auto it = std::ranges::find(items_, url, &Visit::url);
  if (it == items_.end() || it->title == title) return false;
  it->title = title;
  return true;
}

bool Bookmarks::Remove(std::wstring_view url) {
  return std::erase_if(items_, [url](const Visit& page) { return page.url == url; }) != 0;
}

}  // namespace sill
