#include "platform/browser_import.h"

#include <dlfcn.h>
#include <gio/gio.h>
#include <glib.h>

#include <cstdlib>
#include <mutex>
#include <type_traits>

#include "core/utf.h"
#include "platform/browser_sources.h"

namespace sill {

const Sqlite* LoadSqlite() {
  static Sqlite sqlite;
  static const Sqlite* found = nullptr;
  static std::once_flag once;
  std::call_once(once, [] {
    void* lib = dlopen("libsqlite3.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    const auto get = [lib](auto& function, const char* name) {
      function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(lib, name));
    };
    sqlite.module = lib;
    get(sqlite.open_v2, "sqlite3_open_v2");
    get(sqlite.prepare_v2, "sqlite3_prepare_v2");
    get(sqlite.step, "sqlite3_step");
    get(sqlite.column_text, "sqlite3_column_text");
    get(sqlite.column_int64, "sqlite3_column_int64");
    get(sqlite.finalize, "sqlite3_finalize");
    get(sqlite.close, "sqlite3_close");
    if (sqlite.open_v2 && sqlite.prepare_v2 && sqlite.step && sqlite.column_text &&
        sqlite.column_int64 && sqlite.finalize && sqlite.close) {
      found = &sqlite;
    }
  });
  return found;
}

std::wstring MakePrivateFolder() {
  std::string pattern = std::string(g_get_tmp_dir()) + "/sill-XXXXXX";
  return mkdtemp(pattern.data()) ? FromUtf8(pattern) : std::wstring();  // mode 0700
}

CopyResult CopyOneFile(const std::wstring& from, const std::wstring& to) {
  GFile* source = g_file_new_for_path(ToUtf8(from).c_str());
  GFile* target = g_file_new_for_path(ToUtf8(to).c_str());
  GError* error = nullptr;
  const bool copied = g_file_copy(source, target, G_FILE_COPY_OVERWRITE, nullptr, nullptr, nullptr,
                                  &error) != FALSE;
  const bool missing = !copied && error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
  if (error) g_error_free(error);
  g_object_unref(source);
  g_object_unref(target);
  return copied ? CopyResult::kCopied : missing ? CopyResult::kMissing : CopyResult::kFailed;
}

// The folders of the other browsers come with the next step.
std::vector<OtherBrowser> OtherBrowsers() { return {}; }

}  // namespace sill
