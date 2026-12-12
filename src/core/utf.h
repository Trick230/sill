// UTF-16 and UTF-8 conversion without platform dependencies.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace sill {

// Unpaired surrogates and malformed UTF-8 become U+FFFD.
std::string ToUtf8(std::wstring_view text);
std::wstring FromUtf8(std::string_view text);

// The size of ToUtf8(text), without making it.
size_t Utf8Size(std::wstring_view text);
// How many units of `text` have their UTF-8 within the first `utf8_bytes` bytes of ToUtf8(text):
// never half a surrogate pair.
size_t UnitsIn(std::wstring_view text, size_t utf8_bytes);

}  // namespace sill
