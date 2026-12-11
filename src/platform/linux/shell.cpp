// Placeholder until the Linux implementation: fails closed.
#include "platform/shell.h"

namespace sill {

void OpenPath(NativeWindow, const std::wstring&) {}
void ShowInFolder(const std::wstring&) {}
void OpenOutside(NativeWindow, const std::wstring&) {}
std::wstring ProgramFor(const std::wstring&) { return {}; }
bool FileExists(const std::wstring&) { return false; }
std::wstring DownloadsFolder() { return {}; }
std::string UserLanguage() { return {}; }
std::optional<std::wstring> PickFolder(NativeWindow, const std::wstring&) { return std::nullopt; }
std::optional<std::wstring> PickFile(NativeWindow, const wchar_t*, const wchar_t*) {
  return std::nullopt;
}
std::optional<std::wstring> PickSaveName(NativeWindow, const std::wstring&) { return std::nullopt; }
std::wstring FreePath(const std::wstring& path, const std::function<bool(const std::wstring&)>&) {
  return path;
}
int64_t UnixNow() { return 0; }
int64_t UtcOffsetSeconds() { return 0; }
std::wstring TimeText(int64_t) { return {}; }
std::wstring DateText(int64_t) { return {}; }

}  // namespace sill
