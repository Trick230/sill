// Placeholder until the Linux implementation: fails closed.
#include "platform/file.h"

namespace sill {

std::optional<std::string> ReadWholeFile(const std::wstring&) { return std::nullopt; }
bool WriteFileAtomic(const std::wstring&, std::string_view) { return false; }
bool WriteCacheFile(const std::wstring&, std::string_view) { return false; }
bool AppendFile(const std::wstring&, std::string_view) { return false; }
std::optional<uint64_t> FileAgeMs(const std::wstring&) { return std::nullopt; }
void EraseFile(const std::wstring&) {}
bool EnsureDirectory(const std::wstring&) { return false; }
void EraseFolder(const std::wstring&) {}
std::vector<std::wstring> FilesIn(const std::wstring&, const std::wstring&) { return {}; }
std::vector<std::wstring> FoldersIn(const std::wstring&) { return {}; }
bool Unzip(const std::wstring&, const std::wstring&) { return false; }
std::wstring ExecutablePath() { return {}; }
std::wstring DefaultDataDir() { return {}; }

}  // namespace sill
