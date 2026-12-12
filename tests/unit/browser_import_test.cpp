#include "platform/browser_import.h"

#include <cstdlib>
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
constexpr int kOpenReadWrite = 2;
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

std::string Micros1970(int64_t unix_seconds) { return std::to_string(unix_seconds * 1'000'000); }

// The columns of Firefox that the import reads, with their real names.
bool FillFirefoxHistory(const Connection& db) {
  const int64_t now = UnixNow();
  const std::string sql =
      "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url LONGVARCHAR, title LONGVARCHAR, "
      "hidden INTEGER DEFAULT 0 NOT NULL);"
      "CREATE TABLE moz_historyvisits(id INTEGER PRIMARY KEY, from_visit INTEGER, place_id "
      "INTEGER, "
      "visit_date INTEGER, visit_type INTEGER);"
      "INSERT INTO moz_places VALUES(1, 'https://a.example/', 'Older', 0);"
      "INSERT INTO moz_places VALUES(2, 'https://b.example/', 'N\xc3\xbcn \xe2\x82\xac', 0);"
      "INSERT INTO moz_places VALUES(3, 'https://hidden.example/', 'Hidden', 1);"
      "INSERT INTO moz_places VALUES(4, 'https://old.example/', 'Too old', 0);"
      "INSERT INTO moz_places VALUES(5, 'https://t4.example/', 'Type 4', 0);"
      "INSERT INTO moz_places VALUES(6, 'https://t7.example/', 'Type 7', 0);"
      "INSERT INTO moz_places VALUES(7, 'https://t8.example/', 'Type 8', 0);"
      "INSERT INTO moz_places VALUES(8, 'https://long.example/' || hex(zeroblob(1100)), '', 0);"
      "INSERT INTO moz_historyvisits VALUES(1, 0, 2, " +
      Micros1970(now - 3600) + ", 1);" + "INSERT INTO moz_historyvisits VALUES(2, 0, 1, " +
      Micros1970(now - 7200) + ", 2);" + "INSERT INTO moz_historyvisits VALUES(3, 0, 3, " +
      Micros1970(now - 1800) + ", 1);" + "INSERT INTO moz_historyvisits VALUES(4, 0, 4, " +
      Micros1970(now - 30 * 86400) + ", 1);" + "INSERT INTO moz_historyvisits VALUES(5, 0, 5, " +
      Micros1970(now - 100) + ", 4);" + "INSERT INTO moz_historyvisits VALUES(6, 0, 6, " +
      Micros1970(now - 100) + ", 7);" + "INSERT INTO moz_historyvisits VALUES(7, 0, 7, " +
      Micros1970(now - 100) + ", 8);" + "INSERT INTO moz_historyvisits VALUES(8, 0, 8, " +
      Micros1970(now - 100) + ", 1);";
  return db.Run(sql.c_str());
}

constexpr const char* kFirefoxBookmarkTables =
    "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url LONGVARCHAR, title LONGVARCHAR, "
    "hidden INTEGER DEFAULT 0 NOT NULL);"
    "CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER DEFAULT NULL, "
    "parent INTEGER, position INTEGER, title LONGVARCHAR, dateAdded INTEGER, guid TEXT);";

// The roots as Firefox makes them, `with_tags` for the row of the tags.
std::string FirefoxBookmarkRows(bool with_tags) {
  std::string sql =
      "INSERT INTO moz_bookmarks VALUES(1, 2, NULL, 0, 0, '', 0, 'root________');"
      "INSERT INTO moz_bookmarks VALUES(2, 2, NULL, 1, 0, 'menu', 0, 'menu________');"
      "INSERT INTO moz_bookmarks VALUES(3, 2, NULL, 1, 1, 'toolbar', 0, 'toolbar_____');"
      "INSERT INTO moz_bookmarks VALUES(5, 2, NULL, 2, 0, 'Work', 0, 'abcdefghijkl');"
      "INSERT INTO moz_places VALUES(1, 'https://top.example/', 'Page of top', 0);"
      "INSERT INTO moz_places VALUES(2, 'https://work.example/', 'Fallback title', 0);"
      "INSERT INTO moz_places VALUES(3, 'place:type=6&sort=14', 'A query', 0);"
      "INSERT INTO moz_bookmarks VALUES(10, 1, 1, 3, 0, 'Top', 1700000000000000, 'aaaaaaaaaaaa');"
      "INSERT INTO moz_bookmarks VALUES(11, 1, 2, 5, 0, NULL, 0, 'bbbbbbbbbbbb');"
      "INSERT INTO moz_bookmarks VALUES(13, 1, 3, 3, 1, 'Query', 1, 'dddddddddddd');";
  if (with_tags) {
    sql +=
        "INSERT INTO moz_bookmarks VALUES(4, 2, NULL, 1, 2, 'tags', 0, 'tags________');"
        "INSERT INTO moz_bookmarks VALUES(6, 2, NULL, 4, 0, 'mytag', 0, 'tagtagtagtag');"
        "INSERT INTO moz_bookmarks VALUES(12, 1, 1, 6, 0, NULL, 0, 'cccccccccccc');";
  }
  return sql;
}

void CheckFirefoxBookmarks(const std::vector<ImportedBookmark>& out) {
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(out[0].page.url == L"https://top.example/");
  CHECK(out[0].page.title == L"Top");
  CHECK(out[0].folder.empty());  // the toolbar is no folder
  CHECK(out[0].page.time == 1'700'000'000);
  CHECK(out[1].page.url == L"https://work.example/");
  CHECK(out[1].page.title == L"Fallback title");  // from the page
  CHECK(out[1].folder == L"Work");
  CHECK(out[1].page.time > UnixNow() - 100);  // no time of its own: now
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
  {
    // The main file alone has no tables: the rows are really only in the log.
    const std::wstring alone = JoinPath(folder.path(), L"alone");
    CHECK(CopyOneFile(path, alone) == CopyResult::kCopied);
    Connection copy(*sqlite, alone, kOpenReadWrite);
    CHECK(copy.Run("SELECT count(*) FROM sqlite_master;"));
    CHECK(!copy.Run("SELECT count(*) FROM urls;"));
  }
  // Read through copies, as the source is open.
  const auto bytes = [&folder](const std::wstring& file) {
    const std::wstring copy = JoinPath(folder.path(), L"bytes");
    CHECK(CopyOneFile(file, copy) == CopyResult::kCopied);
    return ReadWholeFile(copy).value_or("");
  };
  const std::string database = bytes(path);
  const std::string log = bytes(path + L"-wal");
  CHECK(!database.empty() && !log.empty());
  CheckHistory(HistoryOf({L"Test", folder.path()}, 7));
  CHECK(bytes(path) == database);  // the original is not touched
  CHECK(bytes(path + L"-wal") == log);
}

TEST(BrowserImportPrivateFolder) {
  std::wstring path;
  {
    const PrivateFolder folder;
    path = folder.path();
    CHECK(!path.empty() && FileExists(path));
    CHECK(WriteFileAtomic(JoinPath(path, L"inside"), "x"));
#ifndef _WIN32
    std::error_code error;
    const auto mode = std::filesystem::status(ToUtf8(path), error).permissions();
    CHECK(mode == std::filesystem::perms::owner_all);
#endif
  }
  CHECK(!path.empty() && !FileExists(path));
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

TEST(BrowserImportFirefoxHistoryOf) {
  const Sqlite* sqlite = LoadSqlite();
  CHECK(sqlite != nullptr);
  if (!sqlite) return;
  const TempFolder folder;
  {
    Connection db(*sqlite, JoinPath(folder.path(), L"places.sqlite"), kOpenCreate);
    CHECK(FillFirefoxHistory(db));
  }
  OtherBrowser browser{L"Test", folder.path()};
  browser.firefox = true;
  CheckHistory(HistoryOf(browser, 7));
  CHECK(FileExists(JoinPath(folder.path(), L"places.sqlite")));
}

TEST(BrowserImportFirefoxBookmarksOf) {
  const Sqlite* sqlite = LoadSqlite();
  CHECK(sqlite != nullptr);
  if (!sqlite) return;
  const TempFolder folder;
  {
    Connection db(*sqlite, JoinPath(folder.path(), L"places.sqlite"), kOpenCreate);
    CHECK(db.Run((std::string(kFirefoxBookmarkTables) + FirefoxBookmarkRows(true)).c_str()));
  }
  OtherBrowser browser{L"Test", folder.path()};
  browser.firefox = true;
  CheckFirefoxBookmarks(BookmarksOf(browser));
}

TEST(BrowserImportFirefoxBookmarksWithoutTagsRow) {
  const Sqlite* sqlite = LoadSqlite();
  CHECK(sqlite != nullptr);
  if (!sqlite) return;
  const TempFolder folder;
  {
    Connection db(*sqlite, JoinPath(folder.path(), L"places.sqlite"), kOpenCreate);
    CHECK(db.Run((std::string(kFirefoxBookmarkTables) + FirefoxBookmarkRows(false)).c_str()));
  }
  OtherBrowser browser{L"Test", folder.path()};
  browser.firefox = true;
  CheckFirefoxBookmarks(BookmarksOf(browser));  // a missing tags row must not hide them
}

TEST(BrowserImportFirefoxMissing) {
  const TempFolder folder;
  OtherBrowser browser{L"Test", folder.path()};
  browser.firefox = true;
  CHECK(HistoryOf(browser, 7).empty());
  CHECK(BookmarksOf(browser).empty());
}

TEST(BrowserImportFirefoxProfileFolder) {
  const TempFolder folder;
  const std::wstring root = folder.path();
  CHECK(FirefoxProfileFolder(root).empty());  // no profiles.ini
  CHECK(WriteNewFile(JoinPath(root, L"profiles.ini"),
                     "[Profile0]\r\nIsRelative=1\r\nPath=Profiles/none\r\n"
                     "[Profile1]\r\nIsRelative=1\r\nPath=Profiles/real\r\n"
                     "[Profile2]\r\nIsRelative=1\r\nPath=../escape\r\n"));
  CHECK(FirefoxProfileFolder(root).empty());  // listed, but no places.sqlite
  const std::wstring real = JoinPath(JoinPath(root, L"Profiles"), L"real");
  CHECK(EnsureDirectory(real));
  CHECK(WriteNewFile(JoinPath(real, L"places.sqlite"), "x"));
  CHECK(FirefoxProfileFolder(root) == real);  // the first one that has the file
}

#ifndef _WIN32
namespace {

// Sets an environment variable for one test and puts it back.
class EnvironmentVariable {
 public:
  EnvironmentVariable(const char* name, const std::string& value) : name_(name) {
    const char* before = getenv(name);
    had_ = before != nullptr;
    if (before) saved_ = before;
    setenv(name, value.c_str(), 1);
  }
  EnvironmentVariable(const EnvironmentVariable&) = delete;
  EnvironmentVariable& operator=(const EnvironmentVariable&) = delete;
  ~EnvironmentVariable() {
    if (had_) {
      setenv(name_, saved_.c_str(), 1);
    } else {
      unsetenv(name_);
    }
  }

 private:
  const char* name_;
  bool had_ = false;
  std::string saved_;
};

bool Has(const std::vector<OtherBrowser>& list, const wchar_t* name, const std::wstring& folder,
         bool firefox) {
  for (const OtherBrowser& browser : list) {
    if (browser.name == name && browser.folder == folder && browser.firefox == firefox) return true;
  }
  return false;
}

bool Put(const std::wstring& folder, const wchar_t* name) {
  return EnsureDirectory(folder) && WriteNewFile(JoinPath(folder, name), "x");
}

}  // namespace

TEST(BrowserImportOtherBrowsersNothingThere) {
  const TempFolder home;
  const EnvironmentVariable home_variable("HOME", ToUtf8(home.path()));
  const EnvironmentVariable config_variable("XDG_CONFIG_HOME",
                                            ToUtf8(JoinPath(home.path(), L"cfg")));
  CHECK(OtherBrowsers().empty());
}

TEST(BrowserImportOtherBrowsersLinux) {
  const TempFolder home;
  const std::wstring config = JoinPath(home.path(), L"cfg");
  const EnvironmentVariable home_variable("HOME", ToUtf8(home.path()));
  const EnvironmentVariable config_variable("XDG_CONFIG_HOME", ToUtf8(config));
  const std::wstring brave = JoinPath(config, L"BraveSoftware/Brave-Browser/Default");
  const std::wstring flatpak =
      JoinPath(home.path(), L".var/app/com.google.Chrome/config/google-chrome/Default");
  const std::wstring snap = JoinPath(home.path(), L"snap/chromium/common/chromium/Default");
  CHECK(Put(brave, L"Bookmarks"));
  CHECK(Put(flatpak, L"History"));
  CHECK(Put(snap, L"Bookmarks"));
  CHECK(EnsureDirectory(JoinPath(config, L"vivaldi/Default")));  // no data in it: not listed

  struct Root {
    const wchar_t* relative;  // from the home
    const wchar_t* label;
  };
  const Root roots[] = {
      {L".mozilla/firefox", L"Firefox"},
      {L"cfg/mozilla/firefox", L"Firefox"},
      {L"snap/firefox/common/.mozilla/firefox", L"Firefox (Snap)"},
      {L".var/app/org.mozilla.firefox/.mozilla/firefox", L"Firefox (Flatpak)"},
  };
  std::vector<std::wstring> profiles;
  for (const Root& root : roots) {
    const std::wstring base = JoinPath(home.path(), root.relative);
    const std::wstring profile = JoinPath(base, L"Profiles/x.default");
    CHECK(Put(profile, L"places.sqlite"));
    CHECK(WriteNewFile(JoinPath(base, L"profiles.ini"),
                       "[Profile0]\nIsRelative=1\nPath=Profiles/x.default\nDefault=1\n"));
    profiles.push_back(profile);
  }

  const auto list = OtherBrowsers();
  CHECK(Has(list, L"Brave", brave, false));
  CHECK(Has(list, L"Chrome (Flatpak)", flatpak, false));
  CHECK(Has(list, L"Chromium (Snap)", snap, false));
  for (size_t i = 0; i < profiles.size(); ++i) CHECK(Has(list, roots[i].label, profiles[i], true));
  CHECK(list.size() == 7);  // not Vivaldi
}
#endif
