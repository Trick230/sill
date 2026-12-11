#include "platform/shell.h"

#include <windows.h>

#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include "platform/com_ptr.h"

namespace sill {
namespace {

constexpr int64_t kEpoch = 116'444'736'000'000'000;  // 1970 in file time
constexpr int64_t kTicks = 10'000'000;               // in a second

SYSTEMTIME LocalTime(int64_t unix_time) {
  ULARGE_INTEGER ticks;
  ticks.QuadPart = static_cast<ULONGLONG>(unix_time * kTicks + kEpoch);
  const FILETIME file{ticks.LowPart, ticks.HighPart};
  SYSTEMTIME utc{};
  SYSTEMTIME local{};
  FileTimeToSystemTime(&file, &utc);
  SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
  return local;
}

std::optional<std::wstring> ResultOf(IFileDialog* dialog, HWND parent) {
  if (dialog->Show(parent) != S_OK) return std::nullopt;
  ComPtr<IShellItem> item;
  if (FAILED(dialog->GetResult(item.Out()))) return std::nullopt;
  PWSTR path = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return std::nullopt;
  std::wstring out = path;
  CoTaskMemFree(path);
  return out;
}

void StartIn(IFileDialog* dialog, const std::wstring& folder) {
  ComPtr<IShellItem> item;
  if (!folder.empty() &&
      SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(item.Out())))) {
    dialog->SetFolder(item.get());
  }
}

}  // namespace

void OpenPath(NativeWindow parent, const std::wstring& path) {
  ShellExecuteW(parent, nullptr, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void OpenOutside(NativeWindow parent, const std::wstring& uri) {
  // Not a path, nor what Windows runs by itself.
  if (ProgramFor(uri.substr(0, uri.find(L':'))).empty()) return;
  // It is put between quotes in the command of the program: none of it may end them.
  constexpr std::wstring_view kUnsafe = L" \"<>\\^`{|}";
  std::wstring safe;
  for (const wchar_t c : uri) {
    if (c > 0x20 && c != 0x7F && kUnsafe.find(c) == std::wstring_view::npos) {
      safe += c;
    } else {
      constexpr wchar_t kHex[] = L"0123456789ABCDEF";
      safe += L'%';
      safe += kHex[(c >> 4) & 15];
      safe += kHex[c & 15];
    }
  }
  ShellExecuteW(parent, L"open", safe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::wstring ProgramFor(const std::wstring& scheme) {
  constexpr const wchar_t* kNever[] = {
      L"file", L"shell", L"search-ms", L"search", L"ms-msdt", L"javascript",     L"vbscript",
      L"data", L"mk",    L"res",       L"hcp",    L"ms-help", L"ms-appinstaller"};
  if (scheme.size() < 2) return {};
  for (const wchar_t* never : kNever) {
    if (lstrcmpiW(scheme.c_str(), never) == 0) return {};
  }
  wchar_t name[128];
  DWORD size = ARRAYSIZE(name);
  if (FAILED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_FRIENDLYAPPNAME, scheme.c_str(),
                               nullptr, name, &size))) {
    return {};
  }
  // Windows asks which one.
  wchar_t path[MAX_PATH];
  DWORD length = ARRAYSIZE(path);
  if (SUCCEEDED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_EXECUTABLE, scheme.c_str(), nullptr,
                                  path, &length)) &&
      lstrcmpiW(PathFindFileNameW(path), L"OpenWith.exe") == 0) {
    return L"another program";
  }
  return name;
}

void ShowInFolder(const std::wstring& path) {
  PIDLIST_ABSOLUTE item = nullptr;
  if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr))) return;
  SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
  CoTaskMemFree(item);
}

bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring DownloadsFolder() {
  PWSTR path = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path))) out = path;
  CoTaskMemFree(path);
  return out;
}

std::string UserLanguage() {
  wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
  if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) == 0) return {};
  std::string out;
  for (const wchar_t* c = name; *c >= L'a' && *c <= L'z'; ++c) out += static_cast<char>(*c);
  return out;
}

std::optional<std::wstring> PickFolder(NativeWindow parent, const std::wstring& current) {
  ComPtr<IFileOpenDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(dialog.Out())))) {
    return std::nullopt;
  }
  FILEOPENDIALOGOPTIONS options = 0;
  dialog->GetOptions(&options);
  dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  StartIn(dialog.get(), current);
  return ResultOf(dialog.get(), parent);
}

std::optional<std::wstring> PickFile(NativeWindow parent, const wchar_t* kind,
                                     const wchar_t* pattern) {
  ComPtr<IFileOpenDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(dialog.Out())))) {
    return std::nullopt;
  }
  const COMDLG_FILTERSPEC filter{kind, pattern};
  dialog->SetFileTypes(1, &filter);
  return ResultOf(dialog.get(), parent);
}

std::optional<std::wstring> PickSaveName(NativeWindow parent, const std::wstring& suggested) {
  ComPtr<IFileSaveDialog> dialog;
  if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(dialog.Out())))) {
    return std::nullopt;
  }
  const size_t slash = suggested.find_last_of(L'\\');
  if (slash != std::wstring::npos) StartIn(dialog.get(), suggested.substr(0, slash));
  dialog->SetFileName(suggested.substr(slash == std::wstring::npos ? 0 : slash + 1).c_str());
  return ResultOf(dialog.get(), parent);
}

std::wstring FreePath(const std::wstring& path,
                      const std::function<bool(const std::wstring&)>& taken) {
  if (!FileExists(path) && !taken(path)) return path;
  const size_t slash = path.find_last_of(L'\\');
  size_t dot = path.find_last_of(L'.');
  if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) dot = path.size();
  for (int i = 2; i < 1'000; ++i) {
    std::wstring other = path.substr(0, dot) + L" (" + std::to_wstring(i) + L")" + path.substr(dot);
    if (!FileExists(other) && !taken(other)) return other;
  }
  return path;
}

int64_t UnixNow() {
  FILETIME now;
  GetSystemTimeAsFileTime(&now);
  const ULARGE_INTEGER ticks{{now.dwLowDateTime, now.dwHighDateTime}};
  return (static_cast<int64_t>(ticks.QuadPart) - kEpoch) / kTicks;
}

int64_t UtcOffsetSeconds() {
  TIME_ZONE_INFORMATION zone{};
  const DWORD kind = GetTimeZoneInformation(&zone);
  const LONG extra = kind == TIME_ZONE_ID_DAYLIGHT ? zone.DaylightBias : zone.StandardBias;
  return -60LL * (zone.Bias + (kind == TIME_ZONE_ID_UNKNOWN ? 0 : extra));
}

std::wstring TimeText(int64_t unix_time) {
  const SYSTEMTIME time = LocalTime(unix_time);
  wchar_t text[64];
  return GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, text, 64) > 0
             ? text
             : L"";
}

std::wstring DateText(int64_t unix_time) {
  const SYSTEMTIME time = LocalTime(unix_time);
  wchar_t text[128];
  return GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &time, nullptr, text, 128,
                         nullptr) > 0
             ? text
             : L"";
}

}  // namespace sill
