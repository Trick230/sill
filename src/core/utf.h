// UTF-16 and UTF-8 conversion without platform dependencies.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// Unpaired surrogates and malformed UTF-8 become U+FFFD.
std::string ToUtf8(std::wstring_view text);
std::wstring FromUtf8(std::string_view text);

}  // namespace sill
