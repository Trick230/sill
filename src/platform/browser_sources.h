// Internal to browser_import: what each system supplies to the shared code in browser_import.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "platform/file.h"

#ifdef _WIN32
#define SILL_SQLITE_CALL __stdcall  // WINAPI; no effect on x64
#else
#define SILL_SQLITE_CALL
#endif

namespace sill {

// The UTF-8 API of the SQLite of the system, loaded only when needed (winsqlite3.dll from System32
// on Windows, libsqlite3.so.0 on Linux). All or nothing.
struct Sqlite {
  void* module = nullptr;  // for a test that needs one more function
  int(SILL_SQLITE_CALL* open_v2)(const char*, void**, int, const char*) = nullptr;
  int(SILL_SQLITE_CALL* prepare_v2)(void*, const char*, int, void**, const char**) = nullptr;
  int(SILL_SQLITE_CALL* step)(void*) = nullptr;
  const unsigned char*(SILL_SQLITE_CALL* column_text)(void*, int) = nullptr;
  int64_t(SILL_SQLITE_CALL* column_int64)(void*, int) = nullptr;
  int(SILL_SQLITE_CALL* finalize)(void*) = nullptr;
  int(SILL_SQLITE_CALL* close)(void*) = nullptr;
};

// Null when it is missing or incomplete. Never unloaded.
const Sqlite* LoadSqlite();

// A new folder that only this user can use ("" when it fails).
std::wstring MakePrivateFolder();

// One that is erased with everything in it, on every exit path.
class PrivateFolder {
 public:
  PrivateFolder() : path_(MakePrivateFolder()) {}
  PrivateFolder(const PrivateFolder&) = delete;
  PrivateFolder& operator=(const PrivateFolder&) = delete;
  ~PrivateFolder() {
    if (!path_.empty()) EraseFolder(path_);
  }

  const std::wstring& path() const { return path_; }

 private:
  std::wstring path_;
};

enum class CopyResult { kCopied, kMissing, kFailed };

// Replaces `to` when it is there.
CopyResult CopyOneFile(const std::wstring& from, const std::wstring& to);

// The profile folder of Firefox found through root\profiles.ini: the first candidate that has a
// places.sqlite, "" when none. Shared; used by OtherBrowsers.
std::wstring FirefoxProfileFolder(const std::wstring& root);

// Whether two copies of a "-wal" were taken from the same state: the first 32 bytes (the header,
// with the salts of the log) are the same, and absent counts as empty.
bool WalHeadersMatch(std::string_view first, std::string_view second);

}  // namespace sill
