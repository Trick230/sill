// Joins a folder and a name with the separator of the system.
#pragma once

#include <string>
#include <string_view>

namespace sill {

#ifdef _WIN32
inline constexpr wchar_t kPathSeparator = L'\\';
#else
inline constexpr wchar_t kPathSeparator = L'/';
#endif

// "folder<separator>name". No second separator when the folder ends with one; the name alone when
// the folder is empty.
std::wstring JoinPath(std::wstring_view folder, std::wstring_view name);

}  // namespace sill
