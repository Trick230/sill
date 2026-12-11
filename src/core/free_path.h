// Picks a file name that is not taken.
#pragma once

#include <functional>
#include <string>

namespace sill {

// The path, or one like "name (2).zip" when `taken` says it is. The last separator is a backslash
// or a slash.
std::wstring FreePath(const std::wstring& path,
                      const std::function<bool(const std::wstring&)>& taken);

}  // namespace sill
