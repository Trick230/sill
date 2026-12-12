#include "platform/file.h"

#include <windows.h>

#include <shlobj.h>

#include "platform/handle.h"

namespace sill {
namespace {

constexpr LONGLONG kMaxFileSize = 64 << 20;

std::wstring ExecutableDir() {
  const std::wstring path = ExecutablePath();
  const size_t slash = path.find_last_of(L'\\');
  return slash == std::wstring::npos ? std::wstring(L".") : path.substr(0, slash);
}

bool IsDirectory(const std::wstring& path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

}  // namespace

std::optional<std::string> ReadWholeFile(const std::wstring& path) {
  const UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  LARGE_INTEGER size{};
  if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart > kMaxFileSize) {
    return std::nullopt;
  }
  std::string data(static_cast<size_t>(size.QuadPart), '\0');
  DWORD read = 0;
  if (!ReadFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &read, nullptr) ||
      read != data.size()) {
    return std::nullopt;
  }
  return data;
}

bool WriteFileAtomic(const std::wstring& path, std::string_view data) {
  const std::wstring temp = path + L".tmp";
  {
    const UniqueHandle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                        FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD written = 0;
    if (!file ||
        !WriteFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &written, nullptr) ||
        written != data.size() || !FlushFileBuffers(file.get())) {
      return false;
    }
  }
  const std::wstring backup = path + L".bak";
  if (ReplaceFileW(path.c_str(), temp.c_str(), backup.c_str(), REPLACEFILE_IGNORE_MERGE_ERRORS,
                   nullptr, nullptr)) {
    return true;
  }
  return MoveFileExW(temp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

bool WriteCacheFile(const std::wstring& path, std::string_view data) {
  const UniqueHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr));
  DWORD written = 0;
  return file &&
         WriteFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
         written == data.size();
}

bool AppendFile(const std::wstring& path, std::string_view data) {
  const UniqueHandle file(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
  DWORD written = 0;
  return file &&
         WriteFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
         written == data.size();
}

std::optional<uint64_t> FileAgeMs(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return std::nullopt;
  FILETIME now_time;
  GetSystemTimeAsFileTime(&now_time);
  const auto ticks = [](FILETIME t) {
    return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
  };
  const uint64_t now = ticks(now_time);
  const uint64_t written = ticks(data.ftLastWriteTime);
  return now > written ? (now - written) / 10'000 : 0;
}

void EraseFile(const std::wstring& path) {
  DeleteFileW(path.c_str());
  DeleteFileW((path + L".bak").c_str());
}

bool DeleteOneFile(const std::wstring& path) {
  if (DeleteFileW(path.c_str())) return true;
  const DWORD error = GetLastError();
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool RemoveEmptyFolder(const std::wstring& path) { return RemoveDirectoryW(path.c_str()) != 0; }

namespace {

std::vector<std::wstring> Names(const std::wstring& pattern, bool folders) {
  std::vector<std::wstring> names;
  WIN32_FIND_DATAW data{};
  const HANDLE find = FindFirstFileW(pattern.c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return names;
  do {
    const std::wstring_view name = data.cFileName;
    const bool folder = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (folder == folders && name != L"." && name != L"..") names.emplace_back(name);
  } while (FindNextFileW(find, &data));
  FindClose(find);
  return names;
}

}  // namespace

std::vector<std::wstring> FilesIn(const std::wstring& folder, const std::wstring& pattern) {
  return Names(folder + L"\\" + pattern, false);
}

std::vector<std::wstring> FoldersIn(const std::wstring& folder) {
  return Names(folder + L"\\*", true);
}

void EraseFolder(const std::wstring& path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) return;
  // Not what a link leads to.
  if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
    for (const std::wstring& name : FilesIn(path, L"*")) {
      SetFileAttributesW((path + L"\\" + name).c_str(), FILE_ATTRIBUTE_NORMAL);
      DeleteFileW((path + L"\\" + name).c_str());
    }
    for (const std::wstring& name : FoldersIn(path)) EraseFolder(path + L"\\" + name);
  }
  RemoveDirectoryW(path.c_str());
}

bool Unzip(const std::wstring& file, const std::wstring& folder) {
  wchar_t system[MAX_PATH]{};
  if (GetSystemDirectoryW(system, MAX_PATH) == 0) return false;
  const std::wstring tool = std::wstring(system) + L"\\tar.exe";
  std::wstring line = L"\"" + tool + L"\" -xf \"" + file + L"\" -C \"" + folder + L"\"";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      nullptr, &startup, &process)) {
    return false;
  }
  constexpr DWORD kMostMs = 60'000;
  DWORD code = 1;
  if (WaitForSingleObject(process.hProcess, kMostMs) == WAIT_OBJECT_0) {
    GetExitCodeProcess(process.hProcess, &code);
  } else {
    TerminateProcess(process.hProcess, 1);
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return code == 0;
}

bool EnsureDirectory(const std::wstring& path) {
  const int result = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
  return result == ERROR_SUCCESS || IsDirectory(path);
}

std::wstring ExecutablePath() {
  std::wstring path(32'768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
  return path;
}

std::wstring DefaultDataDir() {
  std::wstring portable = ExecutableDir() + L"\\data";
  if (IsDirectory(portable)) return portable;
  PWSTR folder = nullptr;
  std::wstring result = portable;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder))) {
    result = std::wstring(folder) + L"\\Sill";
  }
  CoTaskMemFree(folder);
  return result;
}

}  // namespace sill
