// Keys of the indexes that are kept by host: "a.example", or "a.*" for every ending.
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "core/filter_rules.h"

namespace sill {

// A host, or one whose ending is "*".
inline bool IsHostKey(std::string_view key) {
  if (key.ends_with(".*")) key.remove_suffix(2);
  return IsRuleHost(key);
}

// "co.uk" and the like. Not a list of every ending: one that is missed only leaves a filter out.
inline bool IsDoubleEnding(std::string_view ending) {
  const size_t dot = ending.find('.');
  if (dot == std::string_view::npos || ending.size() - dot != 3) return false;
  constexpr std::string_view kSecond[] = {"ac",  "co", "com", "edu", "go",
                                          "gov", "ne", "net", "or",  "org"};
  for (const std::string_view name : kSecond) {
    if (ending.substr(0, dot) == name) return true;
  }
  return false;
}

// The keys that cover a host, from the host itself to its parents. An ending has one part or two.
inline void ForEachHostKey(std::string_view host,
                           const std::function<void(std::string_view)>& function) {
  const size_t last = host.rfind('.');
  const size_t before = last == std::string_view::npos || last == 0 ? std::string_view::npos
                                                                    : host.rfind('.', last - 1);
  for (std::string_view name = host; !name.empty();) {
    function(name);
    const size_t offset = host.size() - name.size();
    if (last != std::string_view::npos && offset < last) {
      function(std::string(host.substr(offset, last - offset)) + ".*");
    }
    if (before != std::string_view::npos && offset < before &&
        IsDoubleEnding(host.substr(before + 1))) {
      function(std::string(host.substr(offset, before - offset)) + ".*");
    }
    const size_t dot = name.find('.');
    if (dot == std::string_view::npos) break;
    name.remove_prefix(dot + 1);
  }
}

}  // namespace sill
