// Turns what is typed in the field into a URL.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sill {

inline constexpr std::wstring_view kDefaultSearch = L"https://www.google.com/search?q=";

// An address becomes a URL; anything else becomes a web search, whose address starts with `search`.
// Empty for blank input.
std::optional<std::wstring> ResolveInput(std::wstring_view input,
                                         std::wstring_view search = kDefaultSearch);

// True for http and https, the only schemes another process may ask Sill to open.
bool IsWebUrl(std::wstring_view url);

// Host part of a URL as it is, with the port, or empty.
std::wstring Host(std::wstring_view url);

// Host part of a URL without "www.", or the URL itself when it has no host.
std::wstring DisplayHost(std::wstring_view url);

// The URL as shown for editing: without https:// when typing it back gives the same page.
std::wstring EditableUrl(std::wstring_view url);

}  // namespace sill
