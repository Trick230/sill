// File access for small state files.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

std::optional<std::string> ReadWholeFile(const std::wstring& path);

// Writes a temporary file, flushes it and swaps it in, keeping the old content as "<path>.bak".
bool WriteFileAtomic(const std::wstring& path, std::string_view data);

// For files that can be rebuilt: not flushed, no backup.
bool WriteCacheFile(const std::wstring& path, std::string_view data);

// Makes a new file that must not exist yet (no link followed, no flush, no backup). False when it
// is there already.
bool WriteNewFile(const std::wstring& path, std::string_view data);

// Adds to the end of a file, which is made when it is not there.
bool AppendFile(const std::wstring& path, std::string_view data);

// Milliseconds since the file was written. Empty when it does not exist.
std::optional<uint64_t> FileAgeMs(const std::wstring& path);

// With the version before.
void EraseFile(const std::wstring& path);
bool EnsureDirectory(const std::wstring& path);

// True when the file is gone, also when it was not there.
bool DeleteOneFile(const std::wstring& path);

// With everything in it.
void EraseFolder(const std::wstring& path);
// Only when the folder is empty.
bool RemoveEmptyFolder(const std::wstring& path);
// Names only. `pattern` as in "*.txt".
std::vector<std::wstring> FilesIn(const std::wstring& folder, const std::wstring& pattern);
std::vector<std::wstring> FoldersIn(const std::wstring& folder);
// Unpacks a zip held in memory into a folder that is new and empty, through ReadZip: names stay
// inside the folder, nothing is overwritten. Paths past the limits of the system (MAX_PATH on
// Windows) fail, and the caller then erases the folder (nothing is kept half way).
bool Unzip(std::string_view zip, const std::wstring& folder);

std::wstring ExecutablePath();

// "data" next to the executable when it exists, otherwise the user's local application data.
std::wstring DefaultDataDir();

}  // namespace sill
