#include "platform/browser_import.h"

#include <filesystem>
#include <string>
#include <system_error>

#include "core/path.h"
#include "core/utf.h"
#include "platform/browser_sources.h"
#include "platform/crypto.h"
#include "platform/file.h"
#include "platform/shell.h"
#include "test.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace sill;

namespace {

constexpr int64_t kEpochSeconds = 11'644'473'600;

// A fresh folder under the system temp folder, erased at the end.
class TempFolder {
 public:
  TempFolder() {
    std::error_code error;
    const std::filesystem::path base = std::filesystem::temp_directory_path(error);
    std::string name = "sill_import_test_";
    for (const char byte : RandomBytes(6)) name += std::to_string(static_cast<unsigned char>(byte));
#ifdef _WIN32
    root_ = (base / name).wstring();
#else
    root_ = FromUtf8((base / name).string());
#endif
    EnsureDirectory(root_);
  }
  TempFolder(const TempFolder&) = delete;
  TempFolder& operator=(const TempFolder&) = delete;
  ~TempFolder() { EraseFolder(root_); }

  const std::wstring& path() const { return root_; }

 private:
  std::wstring root_;
};

using Exec = int(SILL_SQLITE_CALL*)(void*, const char*, void*, void*, char**);

Exec ExecOf(const Sqlite& sqlite) {
  void* function =
#ifdef _WIN32
      reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(sqlite.module), "sqlite3_exec"));
#else
      dlsym(sqlite.module, "sqlite3_exec");
#endif
  return reinterpret_cast<Exec>(function);
}

// A connection that is closed with the object.
class Connection {
 public:
  Connection(const Sqlite& sqlite, const std::wstring& path, int flags) : sqlite_(sqlite) {
    exec_ = ExecOf(sqlite);
    if (sqlite.open_v2(ToUtf8(path).c_str(), &handle_, flags, nullptr) != 0) {
      Close();
    }
  }
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  ~Connection() { Close(); }

  bool Run(const char* sql) const {
    return handle_ && exec_ && exec_(handle_, sql, nullptr, nullptr, nullptr) == 0;
  }

 private:
  void Close() {
    if (handle_) sqlite_.close(handle_);
    handle_ = nullptr;
  }

  const Sqlite& sqlite_;
  Exec exec_ = nullptr;
  void* handle_ = nullptr;
};

constexpr int kOpenReadOnly = 1;
constexpr int kOpenCreate = 6;  // READWRITE | CREATE

std::string Micros(int64_t unix_seconds) {
  return std::to_string((unix_seconds + kEpochSeconds) * 1'000'000);
}

bool FillHistory(const Connection& db) {
  const int64_t now = UnixNow();
  const std::string sql =
      "CREATE TABLE urls(id INTEGER PRIMARY KEY, url TEXT, title TEXT, hidden INTEGER);"
      "CREATE TABLE visits(id INTEGER PRIMARY KEY, url INTEGER, visit_time INTEGER);"
      "INSERT INTO urls VALUES(1, 'https://a.example/', 'Older', 0);"
      "INSERT INTO urls VALUES(2, 'https://b.example/', 'N\xc3\xbcn \xe2\x82\xac', 0);"
      "INSERT INTO urls VALUES(3, 'https://hidden.example/', 'Hidden', 1);"
      "INSERT INTO urls VALUES(4, 'https://old.example/', 'Too old', 0);"
      "INSERT INTO visits VALUES(1, 2, " +
      Micros(now - 3600) + ");" + "INSERT INTO visits VALUES(2, 1, " + Micros(now - 7200) + ");" +
      "INSERT INTO visits VALUES(3, 3, " + Micros(now - 1800) + ");" +
      "INSERT INTO visits VALUES(4, 4, " + Micros(now - 30 * 86400) + ");";
  return db.Run(sql.c_str());
}

void CheckHistory(const std::vector<Visit>& visits) {
  CHECK(visits.size() == 2);
  if (visits.size() != 2) return;
  CHECK(visits[0].url == L"https://a.example/");  // the oldest first
  CHECK(visits[0].title == L"Older");
  CHECK(visits[1].url == L"https://b.example/");
  CHECK(visits[1].title == L"Nün €");
  CHECK(visits[0].time < visits[1].time);
  CHECK(visits[1].time > UnixNow() - 3700 && visits[1].time <= UnixNow() - 3500);
}

}  // namespace

TEST(BrowserImportBookmarksOf) {
  const TempFolder folder;
  const std::string json =
      R"({"roots":{"bookmark_bar":{"children":[)"
      R"({"type":"url","name":"Top","url":"https://top.example/","date_added":"13300000000000000"},)"
      R"({"type":"folder","name":"Work","children":[)"
      R"({"type":"folder","name":"Deep","children":[)"
      R"({"type":"url","name":"Nested","url":"https://deep.example/"}]}]}]},)"
      R"("other":{"children":[]},"synced":{"children":[]}}})";
  CHECK(WriteNewFile(JoinPath(folder.path(), L"Bookmarks"), json));
  const auto out = BookmarksOf({L"Test", folder.path()});
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(out[0].page.url == L"https://top.example/");
  CHECK(out[0].page.title == L"Top");
  CHECK(out[0].folder.empty());
  CHECK(out[0].page.time == 13'300'000'000 - kEpochSeconds);
  CHECK(out[1].page.url == L"https://deep.example/");
  CHECK(out[1].folder == L"Deep");
  CHECK(out[1].page.time > UnixNow() - 100);  // no time of its own: now
}

TEST(BrowserImportBookmarksMissing) {
  const TempFolder folder;
  CHECK(BookmarksOf({L"Test", folder.path()}).empty());
}

TEST(BrowserImportHistoryOf) {
  const Sqlite* sqlite = LoadSqlite();
  CHECK(sqlite != nullptr);  // fails, never skips
  if (!sqlite) return;
  const TempFolder folder;
  {
    Connection db(*sqlite, JoinPath(folder.path(), L"History"), kOpenCreate);
    CHECK(FillHistory(db));
  }
  CheckHistory(HistoryOf({L"Test", folder.path()}, 7));
  CHECK(FileExists(JoinPath(folder.path(), L"History")));  // the original stays
}

TEST(BrowserImportHistoryOfRowsOnlyInWal) {
  const Sqlite* sqlite = LoadSqlite();
  CHECK(sqlite != nullptr);
  if (!sqlite) return;
  const TempFolder folder;
  const std::wstring path = JoinPath(folder.path(), L"History");
  Connection writer(*sqlite, path, kOpenCreate);
  CHECK(writer.Run("PRAGMA journal_mode=WAL;"));
  CHECK(FillHistory(writer));
  // A second connection keeps the source open, so the log is not folded into the database.
  Connection reader(*sqlite, path, kOpenReadOnly);
  CHECK(reader.Run("SELECT count(*) FROM urls;"));
  CHECK(FileExists(path + L"-wal"));
  CheckHistory(HistoryOf({L"Test", folder.path()}, 7));
}

TEST(BrowserImportHistoryOfMissing) {
  const TempFolder folder;
  CHECK(HistoryOf({L"Test", folder.path()}, 7).empty());
}

TEST(BrowserImportWalHeaders) {
  const std::string header(32, 'a');
  CHECK(WalHeadersMatch(header + "frames", header + "other frames"));  // only 32 bytes count
  CHECK(WalHeadersMatch(header, header));
  CHECK(!WalHeadersMatch(header, std::string(31, 'a') + 'b'));
  CHECK(!WalHeadersMatch(header, std::string(16, 'a')));
}

TEST(BrowserImportWalHeadersAbsent) {
  CHECK(WalHeadersMatch("", ""));
  CHECK(!WalHeadersMatch("", std::string(32, 'a')));
  CHECK(!WalHeadersMatch(std::string(32, 'a'), ""));
}
