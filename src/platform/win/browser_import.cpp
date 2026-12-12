#include "platform/browser_import.h"

#include <windows.h>

#include <shlobj.h>

#include <type_traits>

#include "core/path.h"
#include "platform/browser_sources.h"
#include "platform/crypto.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {

const Sqlite* LoadSqlite() {
  static const Sqlite* const found = [] {
    static Sqlite sqlite;
    HMODULE module = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return static_cast<const Sqlite*>(nullptr);
    const auto get = [module](auto& function, const char* name) {
      function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(
          reinterpret_cast<void*>(GetProcAddress(module, name)));
    };
    sqlite.module = module;
    get(sqlite.open_v2, "sqlite3_open_v2");
    get(sqlite.prepare_v2, "sqlite3_prepare_v2");
    get(sqlite.step, "sqlite3_step");
    get(sqlite.column_text, "sqlite3_column_text");
    get(sqlite.column_int64, "sqlite3_column_int64");
    get(sqlite.finalize, "sqlite3_finalize");
    get(sqlite.close, "sqlite3_close");
    if (sqlite.open_v2 && sqlite.prepare_v2 && sqlite.step && sqlite.column_text &&
        sqlite.column_int64 && sqlite.finalize && sqlite.close) {
      return static_cast<const Sqlite*>(&sqlite);
    }
    return static_cast<const Sqlite*>(nullptr);
  }();
  return found;
}

std::wstring MakePrivateFolder() {
  wchar_t temp[MAX_PATH + 1]{};
  const DWORD length = GetTempPathW(MAX_PATH, temp);
  const std::string random = RandomBytes(8);
  if (length == 0 || length >= MAX_PATH || random.size() != 8) return {};
  std::wstring name = L"sill-";
  for (const char byte : random) {
    constexpr wchar_t kDigits[] = L"0123456789abcdef";
    name += kDigits[static_cast<unsigned char>(byte) >> 4];
    name += kDigits[static_cast<unsigned char>(byte) & 15];
  }
  const std::wstring path = JoinPath(temp, name);
  return CreateDirectoryW(path.c_str(), nullptr) ? path : std::wstring();  // fails if it exists
}

CopyResult CopyOneFile(const std::wstring& from, const std::wstring& to) {
  if (CopyFileW(from.c_str(), to.c_str(), FALSE)) return CopyResult::kCopied;
  const DWORD error = GetLastError();
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? CopyResult::kMissing
                                                                        : CopyResult::kFailed;
}

std::vector<OtherBrowser> OtherBrowsers() {
  struct Known {
    const wchar_t* name;
    const wchar_t* folder;
  };
  constexpr Known kKnown[] = {
      {L"Chrome", L"\\Google\\Chrome\\User Data\\Default"},
      {L"Edge", L"\\Microsoft\\Edge\\User Data\\Default"},
      {L"Brave", L"\\BraveSoftware\\Brave-Browser\\User Data\\Default"},
      {L"Vivaldi", L"\\Vivaldi\\User Data\\Default"},
      {L"Helium", L"\\imput\\Helium\\User Data\\Default"},
      {L"Thorium", L"\\Thorium\\User Data\\Default"},
      {L"Chromium", L"\\Chromium\\User Data\\Default"},
  };
  std::vector<OtherBrowser> out;
  PWSTR local = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
    const std::wstring base = local;
    for (const Known& known : kKnown) {
      const std::wstring folder = base + known.folder;
      if (FileExists(folder + L"\\Bookmarks") || FileExists(folder + L"\\History")) {
        out.push_back({known.name, folder});
      }
    }
  }
  CoTaskMemFree(local);
  PWSTR roaming = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
    const std::wstring profile = FirefoxProfileFolder(JoinPath(roaming, L"Mozilla\\Firefox"));
    if (!profile.empty()) out.push_back({L"Firefox", profile, true});
  }
  CoTaskMemFree(roaming);
  return out;
}

}  // namespace sill
