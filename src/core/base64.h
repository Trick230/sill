// What is written as text in "data:" addresses.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sill {

// Nothing when it is not base64.
std::optional<std::string> DecodeBase64(std::wstring_view text);

std::string ToBase64(std::string_view data);

}  // namespace sill
