// What Windows does for files and folders, and the clock of the user.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "platform/native_window.h"

namespace sill {

// Both only after the user asked for it.
void OpenPath(NativeWindow parent, const std::wstring& path);
void ShowInFolder(const std::wstring& path);
void OpenOutside(NativeWindow parent, const std::wstring& uri);

// The program that opens such links, or nothing.
std::wstring ProgramFor(const std::wstring& scheme);

bool FileExists(const std::wstring& path);
std::wstring DownloadsFolder();
// The language of the user, as two or three lower-case letters ("pt"), or nothing.
std::string UserLanguage();

// Runs once, on the UI thread, with nothing when the user changes their mind or no picker exists.
// May run before the call returns (Windows: modal dialog) or later (Linux: portal).
using PickDone = std::function<void(std::optional<std::wstring>)>;
void PickFolder(NativeWindow parent, const std::wstring& current, PickDone done);
void PickFile(NativeWindow parent, const wchar_t* kind, const wchar_t* pattern, PickDone done);
void PickSaveName(NativeWindow parent, const std::wstring& suggested, PickDone done);

int64_t UnixNow();
int64_t UtcOffsetSeconds();  // that local time is ahead, now

// In the language of Windows.
std::wstring TimeText(int64_t unix_time);
std::wstring DateText(int64_t unix_time);

}  // namespace sill
