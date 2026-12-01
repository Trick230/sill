// Element hiding filters that CSS alone cannot express, such as `div:has-text(Ad):upward(2)`: a
// selector, then steps that a small script of the page takes on what it found.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct Procedure {
  std::string css;  // what is looked for first; empty when the first step is an XPath
  // Each a name and its argument: "text", "up", "css", "css-before", "css-after", "attr", "path",
  // "minlen", "xpath".
  std::vector<std::pair<std::string, std::string>> steps;
  enum class Action { kHide, kRemove, kStyle } action = Action::kHide;
  std::string style;  // of kStyle: declarations, each with !important
};

// Nothing when it is not one, or has an operator or an argument that is not taken. `is_plain`
// tells whether a selector is plain CSS, for the one before the steps and for :upward(selector).
std::optional<Procedure> ParseProcedure(std::string_view selector,
                                        bool (*is_plain)(std::string_view));

// "selector{declarations}" for a plain selector with :style(...) and nothing else; nothing
// otherwise.
std::optional<std::string> StyleRule(std::string_view selector, bool (*is_plain)(std::string_view));

// A script that applies them to the page, now and as it changes. Empty when there are none.
std::string ProceduralScript(const std::vector<Procedure>& procedures);

}  // namespace sill
