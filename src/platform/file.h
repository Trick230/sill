// File access for small state files.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sill {

std::optional<std::string> ReadWholeFile(const std::wstring& path);

// Writes a temporary file, flushes it and swaps it in, keeping the old content as "<path>.bak".
bool WriteFileAtomic(const std::wstring& path, std::string_view data);

// For files that can be rebuilt: not flushed, no backup.
bool WriteCacheFile(const std::wstring& path, std::string_view data);

// Milliseconds since the file was written. Empty when it does not exist.
std::optional<uint64_t> FileAgeMs(const std::wstring& path);

bool EnsureDirectory(const std::wstring& path);

std::wstring ExecutablePath();

// "data" next to the executable when it exists, otherwise the user's local application data.
std::wstring DefaultDataDir();

}  // namespace sill
