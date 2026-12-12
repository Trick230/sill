#include "platform/browser_import.h"

#include <dlfcn.h>
#include <gio/gio.h>
#include <glib.h>

#include <cstdlib>
#include <mutex>
#include <type_traits>

#include "core/path.h"
#include "core/utf.h"
#include "platform/browser_sources.h"
#include "platform/shell.h"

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

namespace {

// A folder from the environment, only when it is absolute.
std::wstring AbsoluteEnvironment(const char* name) {
  const char* value = std::getenv(name);
  return value && value[0] == '/' ? FromUtf8(value) : std::wstring();
}

}  // namespace

std::vector<OtherBrowser> OtherBrowsers() {
  struct Known {
    const wchar_t* name;
    const wchar_t* folder;  // under the config folder
  };
  constexpr Known kNative[] = {
      {L"Chrome", L"google-chrome"},
      {L"Edge", L"microsoft-edge"},
      {L"Brave", L"BraveSoftware/Brave-Browser"},
      {L"Vivaldi", L"vivaldi"},
      {L"Helium", L"net.imput.helium"},
      {L"Thorium", L"thorium"},
      {L"Chromium", L"chromium"},
  };
  struct Flatpak {
    const wchar_t* name;
    const wchar_t* id;
    const wchar_t* folder;  // under ~/.var/app/<id>/config
  };
  constexpr Flatpak kFlatpak[] = {
      {L"Chrome (Flatpak)", L"com.google.Chrome", L"google-chrome"},
      {L"Edge (Flatpak)", L"com.microsoft.Edge", L"microsoft-edge"},
      {L"Brave (Flatpak)", L"com.brave.Browser", L"BraveSoftware/Brave-Browser"},
      {L"Vivaldi (Flatpak)", L"com.vivaldi.Vivaldi", L"vivaldi"},
      {L"Chromium (Flatpak)", L"org.chromium.Chromium", L"chromium"},
  };
  std::wstring home = AbsoluteEnvironment("HOME");
  if (home.empty()) home = FromUtf8(g_get_home_dir());
  std::wstring config = AbsoluteEnvironment("XDG_CONFIG_HOME");
  if (config.empty()) config = JoinPath(home, L".config");

  std::vector<OtherBrowser> out;
  const auto add_chromium = [&out](const wchar_t* name, const std::wstring& folder) {
    if (FileExists(JoinPath(folder, L"Bookmarks")) || FileExists(JoinPath(folder, L"History"))) {
      out.push_back({name, folder});
    }
  };
  for (const Known& known : kNative) {
    add_chromium(known.name, JoinPath(JoinPath(config, known.folder), L"Default"));
  }
  for (const Flatpak& flatpak : kFlatpak) {
    const std::wstring base =
        JoinPath(JoinPath(JoinPath(home, L".var/app"), flatpak.id), L"config");
    add_chromium(flatpak.name, JoinPath(JoinPath(base, flatpak.folder), L"Default"));
  }
  add_chromium(L"Chromium (Snap)", JoinPath(home, L"snap/chromium/common/chromium/Default"));

  struct Root {
    const wchar_t* name;
    std::wstring folder;
  };
  const Root roots[] = {
      {L"Firefox", JoinPath(home, L".mozilla/firefox")},
      {L"Firefox", JoinPath(config, L"mozilla/firefox")},
      {L"Firefox (Snap)", JoinPath(home, L"snap/firefox/common/.mozilla/firefox")},
      {L"Firefox (Flatpak)", JoinPath(home, L".var/app/org.mozilla.firefox/.mozilla/firefox")},
  };
  for (const Root& root : roots) {
    const std::wstring profile = FirefoxProfileFolder(root.folder);
    if (!profile.empty()) out.push_back({root.name, profile, true});
  }
  return out;
}

}  // namespace sill
