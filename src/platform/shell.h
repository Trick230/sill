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

// Empty when the user changes their mind.
std::optional<std::wstring> PickFolder(NativeWindow parent, const std::wstring& current);
std::optional<std::wstring> PickFile(NativeWindow parent, const wchar_t* kind,
                                     const wchar_t* pattern);
std::optional<std::wstring> PickSaveName(NativeWindow parent, const std::wstring& suggested);

// The path, or one like "name (2).zip" when it is taken.
// `taken` says which others are, beside the files there are.
std::wstring FreePath(const std::wstring& path,
                      const std::function<bool(const std::wstring&)>& taken);

int64_t UnixNow();
int64_t UtcOffsetSeconds();  // that local time is ahead, now

// In the language of Windows.
std::wstring TimeText(int64_t unix_time);
std::wstring DateText(int64_t unix_time);

}  // namespace sill
