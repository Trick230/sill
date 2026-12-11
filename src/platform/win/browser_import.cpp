#include "platform/browser_import.h"

#include <windows.h>

#include <shlobj.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "core/json.h"
#include "core/utf.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

// The times of Chromium are microseconds since 1601.
constexpr int64_t kEpochSeconds = 11'644'473'600;
constexpr int64_t kMicroseconds = 1'000'000;
constexpr int kMaxVisits = 50'000;

void Collect(const Json& node, const std::wstring& folder, std::vector<ImportedBookmark>& out) {
  if (node["type"].string == "url") {
    Visit visit;
    visit.time = std::strtoll(node["date_added"].string.c_str(), nullptr, 10) / kMicroseconds -
                 kEpochSeconds;
    visit.url = FromUtf8(node["url"].string);
    visit.title = FromUtf8(node["name"].string);
    if (visit.time <= 0) visit.time = UnixNow();  // one without a time would not be read again
    out.push_back({std::move(visit), folder});
  }
  const std::wstring inside =
      node["type"].string == "folder" ? FromUtf8(node["name"].string) : folder;
  for (const Json& child : node["children"].array) Collect(child, inside, out);
}

// The one that is part of Windows, loaded only when it is needed.
class Sqlite {
 public:
  Sqlite() : module_(LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
    Get(open_, "sqlite3_open16");
    Get(prepare_, "sqlite3_prepare16_v2");
    Get(step_, "sqlite3_step");
    Get(text_, "sqlite3_column_text16");
    Get(number_, "sqlite3_column_int64");
    Get(finalize_, "sqlite3_finalize");
    Get(close_, "sqlite3_close");
  }
  Sqlite(const Sqlite&) = delete;
  Sqlite& operator=(const Sqlite&) = delete;
  ~Sqlite() {
    if (module_) FreeLibrary(module_);
  }

  std::vector<Visit> Visits(const std::wstring& path, int64_t since) const {
    std::vector<Visit> out;
    void* database = nullptr;
    void* statement = nullptr;
    if (!open_ || !prepare_ || !step_ || !text_ || !number_ || !finalize_ || !close_) return out;
    const std::wstring query =
        L"SELECT v.visit_time, u.url, u.title FROM visits v JOIN urls u ON u.id = v.url WHERE "
        L"u.hidden = 0 AND v.visit_time > " +
        std::to_wstring((since + kEpochSeconds) * kMicroseconds) +
        L" ORDER BY v.visit_time DESC LIMIT " + std::to_wstring(kMaxVisits);
    constexpr int kRow = 100;
    if (open_(path.c_str(), &database) == 0 &&
        prepare_(database, query.c_str(), -1, &statement, nullptr) == 0) {
      while (step_(statement) == kRow) {
        Visit visit;
        visit.time = number_(statement, 0) / kMicroseconds - kEpochSeconds;
        if (const auto* url = text_(statement, 1)) visit.url = url;
        if (const auto* title = text_(statement, 2)) visit.title = title;
        out.push_back(std::move(visit));
      }
    }
    if (statement) finalize_(statement);
    if (database) close_(database);
    std::ranges::reverse(out);
    return out;
  }

 private:
  template <class Function>
  void Get(Function& function, const char* name) {
    if (module_) {
      function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module_, name)));
    }
  }

  HMODULE module_;
  int(WINAPI* open_)(const wchar_t*, void**) = nullptr;
  int(WINAPI* prepare_)(void*, const wchar_t*, int, void**, const wchar_t**) = nullptr;
  int(WINAPI* step_)(void*) = nullptr;
  const wchar_t*(WINAPI* text_)(void*, int) = nullptr;
  int64_t(WINAPI* number_)(void*, int) = nullptr;
  int(WINAPI* finalize_)(void*) = nullptr;
  int(WINAPI* close_)(void*) = nullptr;
};

}  // namespace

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
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return out;
  const std::wstring base = local;
  CoTaskMemFree(local);
  for (const Known& known : kKnown) {
    const std::wstring folder = base + known.folder;
    if (FileExists(folder + L"\\Bookmarks") || FileExists(folder + L"\\History")) {
      out.push_back({known.name, folder});
    }
  }
  return out;
}

std::vector<ImportedBookmark> BookmarksOf(const OtherBrowser& browser) {
  std::vector<ImportedBookmark> out;
  const auto data = ReadWholeFile(browser.folder + L"\\Bookmarks");
  const auto json = data ? Json::Parse(*data) : std::nullopt;
  if (!json) return out;
  for (const char* root : {"bookmark_bar", "other", "synced"}) {
    const Json& node = (*json)["roots"][root];
    for (const Json& child : node["children"].array) Collect(child, {}, out);
  }
  return out;
}

std::vector<Visit> HistoryOf(const OtherBrowser& browser, int days) {
  // A copy, as the browser may be writing it.
  wchar_t folder[MAX_PATH]{};
  wchar_t copy[MAX_PATH]{};
  if (GetTempPathW(MAX_PATH, folder) == 0 || GetTempFileNameW(folder, L"sil", 0, copy) == 0) {
    return {};
  }
  std::vector<Visit> out;
  if (CopyFileW((browser.folder + L"\\History").c_str(), copy, FALSE)) {
    constexpr int64_t kDay = 24 * 60 * 60;
    out = Sqlite().Visits(copy, UnixNow() - days * kDay);
  }
  DeleteFileW(copy);
  DeleteFileW((std::wstring(copy) + L"-journal").c_str());
  return out;
}

}  // namespace sill
