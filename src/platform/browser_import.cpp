#include "platform/browser_import.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>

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

std::vector<Visit> Visits(const Sqlite& sqlite, const std::wstring& path, int64_t since) {
  std::vector<Visit> out;
  void* database = nullptr;
  void* statement = nullptr;
  const std::string query =
      "SELECT v.visit_time, u.url, u.title FROM visits v JOIN urls u ON u.id = v.url WHERE "
      "u.hidden = 0 AND v.visit_time > " +
      std::to_string((since + kEpochSeconds) * kMicroseconds) +
      " ORDER BY v.visit_time DESC LIMIT " + std::to_string(kMaxVisits);
  constexpr int kReadWrite = 2;  // SQLITE_OPEN_READWRITE, no create: the copy is there
  constexpr int kRow = 100;
  if (sqlite.open_v2(ToUtf8(path).c_str(), &database, kReadWrite, nullptr) == 0 &&
      sqlite.prepare_v2(database, query.c_str(), -1, &statement, nullptr) == 0) {
    while (sqlite.step(statement) == kRow) {
      Visit visit;
      visit.time = sqlite.column_int64(statement, 0) / kMicroseconds - kEpochSeconds;
      if (const auto* url = sqlite.column_text(statement, 1)) {
        visit.url = FromUtf8(reinterpret_cast<const char*>(url));
      }
      if (const auto* title = sqlite.column_text(statement, 2)) {
        visit.title = FromUtf8(reinterpret_cast<const char*>(title));
      }
      out.push_back(std::move(visit));
    }
  }
  if (statement) sqlite.finalize(statement);
  if (database) sqlite.close(database);
  std::ranges::reverse(out);
  return out;
}

}  // namespace

bool WalHeadersMatch(std::string_view first, std::string_view second) {
  return first.substr(0, kWalHeader) == second.substr(0, kWalHeader);
}

std::vector<ImportedBookmark> BookmarksOf(const OtherBrowser& browser) {
  std::vector<ImportedBookmark> out;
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
  if (folder.path().empty()) return {};
  const std::wstring copy = JoinPath(folder.path(), L"History");
  if (!CopyDatabase(JoinPath(browser.folder, L"History"), copy)) return {};
  constexpr int64_t kDay = 24 * 60 * 60;
  return Visits(*sqlite, copy, UnixNow() - days * kDay);
}

}  // namespace sill
