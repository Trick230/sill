// Pages that only lead to another one, whose address they carry in a parameter.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// The pattern of a filter list, from the start of the text: '*' is anything, '^' is a separator or
// the end.
bool MatchesPattern(std::string_view pattern, std::string_view text);

// Where the address leads to by the index of FilterRules::UrlSkipIndex, or empty. The result is
// always http or https, and another host.
std::string SkipTo(std::string_view index, std::string_view url);

}  // namespace sill
