// File access for small state files.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sill {

std::optional<std::string> ReadWholeFile(const std::wstring& path);

// Writes a temporary file, flushes it and swaps it in, keeping the old content as "<path>.bak".
bool WriteFileAtomic(const std::wstring& path, std::string_view data);

bool EnsureDirectory(const std::wstring& path);

// "data" next to the executable when it exists, otherwise the user's local application data.
std::wstring DefaultDataDir();

}  // namespace sill
