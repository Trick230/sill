// Files, folders and the clock of the user through glib and gio. Pickers are the portal of the
// desktop: asked without blocking, answered on the default main context of the UI thread.
#include "platform/shell.h"

#include <gio/gio.h>
#include <glib.h>
#include <langinfo.h>
#include <locale.h>
#include <sys/stat.h>
#include <time.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>

#include "core/time_format.h"
#include "core/user_language.h"
#include "core/utf.h"

namespace sill {
namespace {

std::string_view Env(const char* name) {
  const char* value = std::getenv(name);
  return value ? value : "";
}

void LaunchUri(const std::string& uri) {
  g_app_info_launch_default_for_uri_async(uri.c_str(), nullptr, nullptr, nullptr, nullptr);
}

// Nothing when the path is not absolute.
std::string UriOfPath(const std::string& path) {
  gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
  std::string out = uri ? uri : "";
  g_free(uri);
  return out;
}

// What a picker waits for.
struct Chooser {
  std::string method;  // of the portal
  std::string parent;
  std::string title;
  bool folder = false;
  std::string kind;  // of the filter, with its pattern
  std::string pattern;
  std::string name;  // suggested, to save
  std::string start;
  PickDone done;
  GDBusConnection* bus = nullptr;
  guint subscription = 0;
  std::string request;  // the path the answer is signalled on
  ~Chooser() {
    if (bus) g_object_unref(bus);
  }
};
using ChooserRef = std::shared_ptr<Chooser>;

// Once, with the answer of the user; the subscription ends here. Always after the call that
// started the picker has returned: the bus is asked for without waiting.
void Finish(Chooser& chooser, std::optional<std::wstring> result) {
  if (!chooser.done) return;
  PickDone done = std::move(chooser.done);
  chooser.done = nullptr;
  g_dbus_connection_signal_unsubscribe(chooser.bus, chooser.subscription);
  done(std::move(result));
}

void OnResponse(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                GVariant* parameters, gpointer data) {
  Chooser& chooser = **static_cast<ChooserRef*>(data);
  if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ua{sv})"))) {
    Finish(chooser, std::nullopt);
    return;
  }
  guint32 code = 1;
  GVariant* results = nullptr;
  g_variant_get(parameters, "(u@a{sv})", &code, &results);
  std::optional<std::wstring> out;
  GVariant* uris =
      code == 0 ? g_variant_lookup_value(results, "uris", G_VARIANT_TYPE("as")) : nullptr;
  if (uris) {
    gsize count = 0;
    const gchar** list = g_variant_get_strv(uris, &count);
    gchar* file = count > 0 ? g_filename_from_uri(list[0], nullptr, nullptr) : nullptr;
    if (file) out = FromUtf8(file);
    g_free(file);
    g_free(list);
    g_variant_unref(uris);
  }
  g_variant_unref(results);
  Finish(chooser, std::move(out));
}

void Subscribe(const ChooserRef& chooser, const std::string& path) {
  chooser->request = path;
  chooser->subscription = g_dbus_connection_signal_subscribe(
      chooser->bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request", "Response",
      path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE, OnResponse, new ChooserRef(chooser),
      [](gpointer data) { delete static_cast<ChooserRef*>(data); });
}

void OnAsked(GObject* source, GAsyncResult* result, gpointer data) {
  const std::unique_ptr<ChooserRef> chooser(static_cast<ChooserRef*>(data));
  GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
  if (!reply) {
    Finish(**chooser, std::nullopt);
    return;
  }
  // An older portal may signal on another path than the one worked out.
  const gchar* handle = nullptr;
  if (g_variant_is_of_type(reply, G_VARIANT_TYPE("(o)"))) g_variant_get(reply, "(&o)", &handle);
  if (handle && (*chooser)->done && (*chooser)->request != handle) {
    g_dbus_connection_signal_unsubscribe((*chooser)->bus, (*chooser)->subscription);
    Subscribe(*chooser, handle);
  }
  g_variant_unref(reply);
}

GVariant* OptionsOf(const Chooser& chooser, const std::string& token) {
  GVariantBuilder options;
  g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
  if (chooser.folder) {
    g_variant_builder_add(&options, "{sv}", "directory", g_variant_new_boolean(TRUE));
  }
  if (!chooser.pattern.empty()) {
    GVariantBuilder patterns;
    g_variant_builder_init(&patterns, G_VARIANT_TYPE("a(us)"));
    g_variant_builder_add(&patterns, "(us)", 0u, chooser.pattern.c_str());
    GVariantBuilder filters;
    g_variant_builder_init(&filters, G_VARIANT_TYPE("a(sa(us))"));
    g_variant_builder_add(&filters, "(sa(us))", chooser.kind.c_str(), &patterns);
    g_variant_builder_add(&options, "{sv}", "filters", g_variant_builder_end(&filters));
  }
  if (!chooser.name.empty()) {
    g_variant_builder_add(&options, "{sv}", "current_name",
                          g_variant_new_string(chooser.name.c_str()));
  }
  if (!chooser.start.empty()) {
    g_variant_builder_add(&options, "{sv}", "current_folder",
                          g_variant_new_bytestring(chooser.start.c_str()));
  }
  return g_variant_builder_end(&options);
}

void OnBus(GObject*, GAsyncResult* result, gpointer data) {
  const std::unique_ptr<ChooserRef> ref(static_cast<ChooserRef*>(data));
  const ChooserRef& chooser = *ref;
  chooser->bus = g_bus_get_finish(result, nullptr);
  if (!chooser->bus) {
    chooser->done(std::nullopt);
    return;
  }
  static unsigned counter = 0;
  const std::string token = "sill_" + std::to_string(++counter);
  std::string sender = g_dbus_connection_get_unique_name(chooser->bus);
  std::string clean;
  for (const char c : sender) {
    if (c != ':') clean += c == '.' ? '_' : c;
  }
  const std::string path = "/org/freedesktop/portal/desktop/request/" + clean + "/" + token;
  // Before the call, as the portal asks: the answer may come at once.
  Subscribe(chooser, path);
  g_dbus_connection_call(chooser->bus, "org.freedesktop.portal.Desktop",
                         "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser",
                         chooser->method.c_str(),
                         g_variant_new("(ss@a{sv})", chooser->parent.c_str(),
                                       chooser->title.c_str(), OptionsOf(*chooser, token)),
                         G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, G_MAXINT, nullptr, OnAsked,
                         new ChooserRef(chooser));
}

void Pick(NativeWindow parent, ChooserRef chooser, PickDone done) {
  if (parent != 0) {
    char text[40];
    std::snprintf(text, sizeof(text), "x11:%lx", parent);
    chooser->parent = text;
  }
  chooser->done = std::move(done);
  g_bus_get(G_BUS_TYPE_SESSION, nullptr, OnBus, new ChooserRef(chooser));
}

// The first one: when that cannot be asked, the folder is opened.
struct Showing {
  std::string uri;
  std::string folder_uri;
};

void OnShown(GObject* source, GAsyncResult* result, gpointer data) {
  const std::unique_ptr<Showing> showing(static_cast<Showing*>(data));
  GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
  if (reply) {
    g_variant_unref(reply);
  } else if (!showing->folder_uri.empty()) {
    LaunchUri(showing->folder_uri);
  }
}

void OnShowBus(GObject*, GAsyncResult* result, gpointer data) {
  std::unique_ptr<Showing> showing(static_cast<Showing*>(data));
  GDBusConnection* bus = g_bus_get_finish(result, nullptr);
  if (!bus) {
    if (!showing->folder_uri.empty()) LaunchUri(showing->folder_uri);
    return;
  }
  const gchar* uris[] = {showing->uri.c_str(), nullptr};
  GVariant* arguments = g_variant_new("(^ass)", uris, "");
  g_dbus_connection_call(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                         "org.freedesktop.FileManager1", "ShowItems", arguments, nullptr,
                         G_DBUS_CALL_FLAGS_NONE, -1, nullptr, OnShown, showing.release());
  g_object_unref(bus);
}

locale_t TimeLocale() {
  static const locale_t locale = [] {
    locale_t made = newlocale(LC_TIME_MASK, "", nullptr);
    return made ? made : newlocale(LC_TIME_MASK, "C", nullptr);
  }();
  return locale;
}

std::wstring Formatted(int64_t unix_time, const char* format) {
  const time_t seconds = static_cast<time_t>(unix_time);
  struct tm local{};
  if (!localtime_r(&seconds, &local)) return {};
  char text[128];
  const size_t length = strftime_l(text, sizeof(text), format, &local, TimeLocale());
  return FromUtf8(std::string_view(text, length));
}

}  // namespace

void OpenPath(NativeWindow, const std::wstring& path) {
  const std::string uri = UriOfPath(ToUtf8(path));
  if (!uri.empty()) LaunchUri(uri);
}

void OpenOutside(NativeWindow, const std::wstring& uri) {
  // Not a path, nor what the desktop runs by itself.
  if (ProgramFor(uri.substr(0, uri.find(L':'))).empty()) return;
  LaunchUri(ToUtf8(uri));
}

std::wstring ProgramFor(const std::wstring& name) {
  constexpr const wchar_t* kNever[] = {L"file", L"javascript", L"vbscript",
                                       L"data", L"ghelp",      L"help"};
  if (name.size() < 2) return {};
  // Schemes are not case sensitive.
  std::wstring scheme = name;
  for (wchar_t& c : scheme) {
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
  }
  for (const wchar_t* never : kNever) {
    if (scheme == never) return {};
  }
  GAppInfo* info = g_app_info_get_default_for_uri_scheme(ToUtf8(scheme).c_str());
  if (!info) return {};
  const char* label = g_app_info_get_display_name(info);
  std::wstring out = label ? FromUtf8(label) : L"";
  g_object_unref(info);
  return out;
}

void ShowInFolder(const std::wstring& path) {
  const std::string file = ToUtf8(path);
  const std::string uri = UriOfPath(file);
  if (uri.empty()) return;
  gchar* folder = g_path_get_dirname(file.c_str());
  auto* showing = new Showing{uri, UriOfPath(folder)};
  g_free(folder);
  g_bus_get(G_BUS_TYPE_SESSION, nullptr, OnShowBus, showing);
}

bool FileExists(const std::wstring& path) {
  struct stat info;
  return stat(ToUtf8(path).c_str(), &info) == 0;
}

std::wstring DownloadsFolder() {
  const std::string_view home = Env("HOME");
  // Without a setting for it, glib answers with the home folder.
  const char* special = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
  if (special && std::string_view(special) != home) return FromUtf8(special);
  if (!home.empty()) return FromUtf8(std::string(home) + "/Downloads");
  return {};
}

std::string UserLanguage() { return LanguageOf(Env("LC_ALL"), Env("LC_MESSAGES"), Env("LANG")); }

void PickFolder(NativeWindow parent, const std::wstring& current, PickDone done) {
  auto chooser = std::make_shared<Chooser>();
  chooser->method = "OpenFile";
  chooser->title = "Choose a folder";
  chooser->folder = true;
  chooser->start = ToUtf8(current);
  Pick(parent, std::move(chooser), std::move(done));
}

void PickFile(NativeWindow parent, const wchar_t* kind, const wchar_t* pattern, PickDone done) {
  auto chooser = std::make_shared<Chooser>();
  chooser->method = "OpenFile";
  chooser->title = "Open a file";
  chooser->kind = ToUtf8(kind);
  chooser->pattern = ToUtf8(pattern);
  Pick(parent, std::move(chooser), std::move(done));
}

void PickSaveName(NativeWindow parent, const std::wstring& suggested, PickDone done) {
  auto chooser = std::make_shared<Chooser>();
  chooser->method = "SaveFile";
  chooser->title = "Save as";
  const size_t slash = suggested.find_last_of(L"/\\");
  if (slash != std::wstring::npos) chooser->start = ToUtf8(suggested.substr(0, slash));
  chooser->name = ToUtf8(suggested.substr(slash == std::wstring::npos ? 0 : slash + 1));
  Pick(parent, std::move(chooser), std::move(done));
}

int64_t UnixNow() {
  timespec now{};
  clock_gettime(CLOCK_REALTIME, &now);
  return now.tv_sec;
}

int64_t UtcOffsetSeconds() {
  const time_t now = time(nullptr);
  struct tm local{};
  return localtime_r(&now, &local) ? local.tm_gmtoff : 0;
}

std::wstring TimeText(int64_t unix_time) {
  // The format of the locale, without seconds.
  const std::string format = WithoutSeconds(nl_langinfo_l(T_FMT, TimeLocale()));
  return Formatted(unix_time, format.c_str());
}

std::wstring DateText(int64_t unix_time) { return Formatted(unix_time, "%x"); }

}  // namespace sill
