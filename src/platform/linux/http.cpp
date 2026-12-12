// libcurl is loaded at run time (all symbols or nothing) and never linked; its headers are used
// for the numbers and prototypes only.
#include "platform/http.h"

#define CURL_DISABLE_DEPRECATION
#include <curl/curl.h>
#include <dlfcn.h>
#include <signal.h>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "core/utf.h"

namespace sill {
namespace {

constexpr std::string_view kLocalhost = "localhost";

struct Libs {
  bool ok = false;
  decltype(&curl_easy_init) easy_init = nullptr;
  decltype(&curl_easy_cleanup) easy_cleanup = nullptr;
  decltype(&curl_easy_setopt) easy_setopt = nullptr;
  decltype(&curl_easy_perform) easy_perform = nullptr;
  decltype(&curl_easy_getinfo) easy_getinfo = nullptr;
  decltype(&curl_url) url_init = nullptr;
  decltype(&curl_url_cleanup) url_cleanup = nullptr;
  decltype(&curl_url_set) url_set = nullptr;
  decltype(&curl_url_get) url_get = nullptr;
  decltype(&curl_free) free = nullptr;
};

template <class Fn>
void Load(void* lib, const char* name, Fn& fn) {
  fn = reinterpret_cast<Fn>(dlsym(lib, name));
}

const Libs& Curl() {
  static Libs libs;
  static std::once_flag once;
  std::call_once(once, [] {
    void* lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libcurl-gnutls.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    Libs found;
    decltype(&curl_global_init) global_init = nullptr;
    Load(lib, "curl_global_init", global_init);
    Load(lib, "curl_easy_init", found.easy_init);
    Load(lib, "curl_easy_cleanup", found.easy_cleanup);
    Load(lib, "curl_easy_setopt", found.easy_setopt);
    Load(lib, "curl_easy_perform", found.easy_perform);
    Load(lib, "curl_easy_getinfo", found.easy_getinfo);
    Load(lib, "curl_url", found.url_init);
    Load(lib, "curl_url_cleanup", found.url_cleanup);
    Load(lib, "curl_url_set", found.url_set);
    Load(lib, "curl_url_get", found.url_get);
    Load(lib, "curl_free", found.free);
    if (!global_init || !found.easy_init || !found.easy_cleanup || !found.easy_setopt ||
        !found.easy_perform || !found.easy_getinfo || !found.url_init || !found.url_cleanup ||
        !found.url_set || !found.url_get || !found.free) {
      return;
    }
    if (global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return;
    // NOSIGNAL stops curl from dealing with SIGPIPE: a cut connection must not end the process.
    struct sigaction current{};
    if (sigaction(SIGPIPE, nullptr, &current) == 0 && current.sa_handler == SIG_DFL) {
      signal(SIGPIPE, SIG_IGN);
    }
    found.ok = true;
    libs = found;
  });
  return libs;
}

struct Url {
  const Libs& libs;
  CURLU* handle;
  explicit Url(const Libs& l) : libs(l), handle(l.url_init()) {}
  ~Url() {
    if (handle) libs.url_cleanup(handle);
  }
  Url(const Url&) = delete;
  Url& operator=(const Url&) = delete;

  std::string Part(CURLUPart part) const {
    char* value = nullptr;
    if (libs.url_get(handle, part, &value, 0) != CURLUE_OK || !value) return {};
    std::string text = value;
    libs.free(value);
    return text;
  }
};

struct Easy {
  const Libs& libs;
  CURL* handle;
  explicit Easy(const Libs& l) : libs(l), handle(l.easy_init()) {}
  ~Easy() {
    if (handle) libs.easy_cleanup(handle);
  }
  Easy(const Easy&) = delete;
  Easy& operator=(const Easy&) = delete;
};

struct Sink {
  std::string body;
  size_t max_bytes;
};

// Returning less than was given stops the transfer. Never throws.
size_t Collect(char* data, size_t size, size_t count, void* user) {
  Sink& sink = *static_cast<Sink*>(user);
  if (size != 0 && count > SIZE_MAX / size) return 0;
  const size_t length = size * count;
  if (length > sink.max_bytes - sink.body.size()) return 0;
  sink.body.append(data, length);
  return length;
}

// https, or http to localhost, by curl's own parser: the one that does the transfer.
// Sets `plain` for the http case.
bool Allowed(const Libs& libs, const std::string& text, bool& plain) {
  Url url(libs);
  if (!url.handle) return false;
  if (libs.url_set(url.handle, CURLUPART_URL, text.c_str(), CURLU_DISALLOW_USER) != CURLUE_OK) {
    return false;
  }
  const std::string scheme = url.Part(CURLUPART_SCHEME);
  if (scheme == "https") {
    plain = false;
    return true;
  }
  plain = true;
  return scheme == "http" && url.Part(CURLUPART_HOST) == kLocalhost;
}

}  // namespace

std::optional<std::string> Download(const std::wstring& url, size_t max_bytes) {
  const std::string text = ToUtf8(url);
  if (text.empty()) return std::nullopt;
  const Libs& libs = Curl();
  if (!libs.ok) return std::nullopt;
  bool plain = false;
  if (!Allowed(libs, text, plain)) return std::nullopt;

  Easy easy(libs);
  if (!easy.handle) return std::nullopt;
  Sink sink{{}, max_bytes};
  auto set = [&](CURLoption option, auto value) {
    return libs.easy_setopt(easy.handle, option, value) == CURLE_OK;
  };
  // Redirects may only go to https; a start at http://localhost is the one plain http.
  const long start_protocols =
      static_cast<long>(plain ? (CURLPROTO_HTTP | CURLPROTO_HTTPS) : CURLPROTO_HTTPS);
  if (!set(CURLOPT_PROTOCOLS, start_protocols) ||
      !set(CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS)) ||
      !set(CURLOPT_WRITEFUNCTION, &Collect) || !set(CURLOPT_WRITEDATA, &sink) ||
      !set(CURLOPT_URL, text.c_str())) {
    return std::nullopt;
  }
  // The rest is best effort; the defaults are safe (certificate checks on, no cookies or auth).
  set(CURLOPT_FOLLOWLOCATION, 1L);
  set(CURLOPT_MAXREDIRS, 10L);
  set(CURLOPT_ACCEPT_ENCODING, "");
  set(CURLOPT_USERAGENT, "Sill");
  set(CURLOPT_NOSIGNAL, 1L);
  set(CURLOPT_CONNECTTIMEOUT_MS, 20000L);
  set(CURLOPT_LOW_SPEED_LIMIT, 1L);
  set(CURLOPT_LOW_SPEED_TIME, 20L);
  if (plain) set(CURLOPT_NOPROXY, "localhost");

  if (libs.easy_perform(easy.handle) != CURLE_OK) return std::nullopt;
  long code = 0;
  if (libs.easy_getinfo(easy.handle, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK || code != 200) {
    return std::nullopt;
  }
  return std::move(sink.body);
}

}  // namespace sill
