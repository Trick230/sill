// Text as it is written in JSON.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// With the quotes.
std::wstring ToJsonString(std::wstring_view text);

// The text of the string value called `name`, wherever it first is. Empty when there is none.
std::wstring JsonStringValue(std::wstring_view json, std::wstring_view name);

// The same for a number that is written with digits only; -1 when there is none.
long long JsonNumberValue(std::wstring_view json, std::wstring_view name);

}  // namespace sill
