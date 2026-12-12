#include "platform/browser_import.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>

#include "core/firefox_profile.h"
#include "core/json.h"
#include "core/path.h"
#include "core/utf.h"
#include "platform/browser_sources.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

// The times of Chromium are microseconds since 1601.
constexpr int64_t kEpochSeconds = 11'644'473'600;
constexpr int64_t kMicroseconds = 1'000'000;
constexpr int kMaxVisits = 50'000;
constexpr size_t kWalHeader = 32;
constexpr int kCopyTries = 3;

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

// The first bytes of a file, empty when it is not there.
std::string HeaderOf(const std::wstring& path) {
#ifdef _WIN32
  const std::filesystem::path file(path);
#else
  const std::filesystem::path file(ToUtf8(path));
#endif
  std::ifstream in(file, std::ios::binary);
  std::string out(kWalHeader, '\0');
  in.read(out.data(), static_cast<std::streamsize>(out.size()));
  out.resize(static_cast<size_t>(in.gcount()));
  return out;
}

// A copy of the database, with its log as "<copy>-wal", for the browser may be writing it. The log
// is copied before and after the database and the copies must agree, else it is tried again. The
// original is only copied, never opened.
bool CopyDatabase(const std::wstring& source, const std::wstring& copy) {
  const std::wstring before = copy + L"-wal-before";
  const std::wstring after = copy + L"-wal";
  for (int attempt = 0; attempt < kCopyTries; ++attempt) {
    for (const std::wstring* file : {&before, &copy, &after}) DeleteOneFile(*file);
    if (CopyOneFile(source + L"-wal", before) == CopyResult::kFailed) continue;
    const CopyResult database = CopyOneFile(source, copy);
    if (database == CopyResult::kMissing) return false;
    if (database == CopyResult::kFailed) continue;
    if (CopyOneFile(source + L"-wal", after) == CopyResult::kFailed) continue;
    if (WalHeadersMatch(HeaderOf(before), HeaderOf(after))) {
      DeleteOneFile(before);
      return true;
    }
  }
  return false;
}

// Runs the query on the copy and gives each row to `on_row`.
template <typename OnRow>
void ForEachRow(const Sqlite& sqlite, const std::wstring& path, const std::string& query,
                OnRow on_row) {
  void* database = nullptr;
  void* statement = nullptr;
  constexpr int kReadWrite = 2;  // SQLITE_OPEN_READWRITE, no create: the copy is there
  constexpr int kRow = 100;
  if (sqlite.open_v2(ToUtf8(path).c_str(), &database, kReadWrite, nullptr) == 0 &&
      sqlite.prepare_v2(database, query.c_str(), -1, &statement, nullptr) == 0) {
    while (sqlite.step(statement) == kRow) on_row(statement);
  }
  if (statement) sqlite.finalize(statement);
  if (database) sqlite.close(database);
}

std::wstring TextOf(const Sqlite& sqlite, void* statement, int column) {
  const auto* text = sqlite.column_text(statement, column);
  return text ? FromUtf8(reinterpret_cast<const char*>(text)) : std::wstring();
}

// The visits of a query that gives the time, the url and the title, newest first.
std::vector<Visit> Visits(const Sqlite& sqlite, const std::wstring& path, const std::string& query,
                          int64_t epoch_seconds) {
  std::vector<Visit> out;
  ForEachRow(sqlite, path, query, [&](void* statement) {
    Visit visit;
    visit.time = sqlite.column_int64(statement, 0) / kMicroseconds - epoch_seconds;
    visit.url = TextOf(sqlite, statement, 1);
    visit.title = TextOf(sqlite, statement, 2);
    out.push_back(std::move(visit));
  });
  std::ranges::reverse(out);
  return out;
}

bool IsFirefoxRoot(std::string_view guid) {
  for (const char* root : {"menu________", "toolbar_____", "unfiled_____", "mobile______"}) {
    if (guid == root) return true;
  }
  return false;
}

std::vector<ImportedBookmark> FirefoxBookmarks(const Sqlite& sqlite, const std::wstring& path) {
  std::vector<ImportedBookmark> out;
  const std::string query =
      "SELECT b.dateAdded, p.url, b.title, p.title, f.title, f.guid FROM moz_bookmarks b "
      "JOIN moz_places p ON p.id = b.fk JOIN moz_bookmarks f ON f.id = b.parent "
      "WHERE b.type = 1 AND p.url NOT LIKE 'place:%' AND f.parent IS NOT "
      "(SELECT id FROM moz_bookmarks WHERE guid = 'tags________') ORDER BY b.parent, b.position";
  ForEachRow(sqlite, path, query, [&](void* statement) {
    Visit visit;
    visit.time = sqlite.column_int64(statement, 0) / kMicroseconds;
    visit.url = TextOf(sqlite, statement, 1);
    if (visit.url.empty()) return;
    visit.title = TextOf(sqlite, statement, 2);
    if (visit.title.empty()) visit.title = TextOf(sqlite, statement, 3);
    if (visit.time <= 0) visit.time = UnixNow();  // one without a time would not be read again
    const auto* guid = sqlite.column_text(statement, 5);
    const bool top = guid && IsFirefoxRoot(reinterpret_cast<const char*>(guid));
    out.push_back({std::move(visit), top ? std::wstring() : TextOf(sqlite, statement, 4)});
  });
  return out;
}

// A private copy of the database of the browser, or nothing: `folder` keeps it.
bool CopyOf(const OtherBrowser& browser, const PrivateFolder& folder, std::wstring& copy) {
  if (folder.path().empty()) return false;
  const wchar_t* name = browser.firefox ? L"places.sqlite" : L"History";
  copy = JoinPath(folder.path(), name);
  return CopyDatabase(JoinPath(browser.folder, name), copy);
}

// "a/b" or "a\b" as folders of the system, one component at a time.
std::wstring JoinComponents(std::wstring folder, const std::wstring& relative) {
  size_t start = 0;
  while (start <= relative.size()) {
    size_t end = relative.find_first_of(L"/\\", start);
    if (end == std::wstring::npos) end = relative.size();
    const std::wstring part = relative.substr(start, end - start);
    if (!part.empty() && part != L".") folder = JoinPath(folder, part);
    start = end + 1;
  }
  return folder;
}

}  // namespace

bool WalHeadersMatch(std::string_view first, std::string_view second) {
  return first.substr(0, kWalHeader) == second.substr(0, kWalHeader);
}

std::wstring FirefoxProfileFolder(const std::wstring& root) {
  const auto ini = ReadWholeFile(JoinPath(root, L"profiles.ini"));
  if (!ini) return {};
  for (const FirefoxProfile& profile : FirefoxProfiles(*ini)) {
    std::wstring path = FromUtf8(profile.path);
    if (profile.is_relative) {
      path = JoinComponents(root, path);
    } else {
#ifdef _WIN32
      std::ranges::replace(path, L'/', L'\\');
#endif
    }
    if (FileExists(JoinPath(path, L"places.sqlite"))) return path;
  }
  return {};
}

std::vector<ImportedBookmark> BookmarksOf(const OtherBrowser& browser) {
  std::vector<ImportedBookmark> out;
  if (browser.firefox) {
    const Sqlite* sqlite = LoadSqlite();
    if (!sqlite) return out;
    const PrivateFolder folder;
    std::wstring copy;
    return CopyOf(browser, folder, copy) ? FirefoxBookmarks(*sqlite, copy) : out;
  }
  const auto data = ReadWholeFile(JoinPath(browser.folder, L"Bookmarks"));
  const auto json = data ? Json::Parse(*data) : std::nullopt;
  if (!json) return out;
  for (const char* root : {"bookmark_bar", "other", "synced"}) {
    const Json& node = (*json)["roots"][root];
    for (const Json& child : node["children"].array) Collect(child, {}, out);
  }
  return out;
}

std::vector<Visit> HistoryOf(const OtherBrowser& browser, int days) {
  const Sqlite* sqlite = LoadSqlite();
  if (!sqlite) return {};
  const PrivateFolder folder;
  std::wstring copy;
  if (!CopyOf(browser, folder, copy)) return {};
  constexpr int64_t kDay = 24 * 60 * 60;
  const int64_t since = UnixNow() - days * kDay;
  if (browser.firefox) {
    // The times of Firefox are microseconds since 1970.
    return Visits(
        *sqlite, copy,
        "SELECT v.visit_date, p.url, p.title FROM moz_historyvisits v JOIN moz_places p ON "
        "p.id = v.place_id WHERE p.hidden = 0 AND v.visit_type NOT IN (4, 7, 8) AND "
        "length(p.url) <= 2048 AND "  // longer ones are not kept, and would fill the memory
        "v.visit_date > " +
            std::to_string(since * kMicroseconds) + " ORDER BY v.visit_date DESC LIMIT " +
            std::to_string(kMaxVisits),
        0);
  }
  return Visits(*sqlite, copy,
                "SELECT v.visit_time, u.url, u.title FROM visits v JOIN urls u ON u.id = v.url "
                "WHERE u.hidden = 0 AND v.visit_time > " +
                    std::to_string((since + kEpochSeconds) * kMicroseconds) +
                    " ORDER BY v.visit_time DESC LIMIT " + std::to_string(kMaxVisits),
                kEpochSeconds);
}

}  // namespace sill
