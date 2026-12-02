// A row of a menu, whoever it comes from.
#pragma once

#include <string>
#include <vector>

namespace sill {

struct MenuItem {
  int id = 0;  // 0 for a line between others
  std::wstring text;
  std::wstring keys;  // the shortcut, as it is shown
  bool enabled = true;
  bool checked = false;
  std::vector<MenuItem> children;
  std::wstring glyph{};  // an icon before the text
};

inline MenuItem MenuLine() { return {}; }

// No lines at the ends, and no two together.
inline std::vector<MenuItem> TidyMenu(std::vector<MenuItem> items) {
  std::vector<MenuItem> out;
  for (MenuItem& item : items) {
    const bool line = item.id == 0;
    if (line && (out.empty() || out.back().id == 0)) continue;
    item.children = TidyMenu(std::move(item.children));
    out.push_back(std::move(item));
  }
  if (!out.empty() && out.back().id == 0) out.pop_back();
  return out;
}

// Without the marks of the keys that choose it: "Save &as" is "Save as".
inline std::wstring PlainLabel(const std::wstring& label) {
  std::wstring out;
  for (size_t i = 0; i < label.size(); ++i) {
    if (label[i] == L'&' && ++i == label.size()) break;
    out += label[i];
  }
  return out;
}

}  // namespace sill
