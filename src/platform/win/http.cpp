#include "platform/http.h"

#include <windows.h>

#include <winhttp.h>

#include <utility>

namespace sill {
namespace {

constexpr int kTimeoutMs = 20'000;

class UniqueInternet {
 public:
  explicit UniqueInternet(HINTERNET handle) : handle_(handle) {}
  UniqueInternet(const UniqueInternet&) = delete;
  UniqueInternet& operator=(const UniqueInternet&) = delete;
  ~UniqueInternet() {
    if (handle_) WinHttpCloseHandle(handle_);
  }
  HINTERNET get() const { return handle_; }
  explicit operator bool() const { return handle_ != nullptr; }

 private:
  HINTERNET handle_;
};

DWORD StatusOf(HINTERNET request) {
  DWORD status = 0;
  DWORD size = sizeof(status);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                      &status, &size, nullptr);
  return status;
}

// Length the server announced, when it did.
std::optional<size_t> LengthOf(HINTERNET request) {
  DWORD length = 0;
  DWORD size = sizeof(length);
  if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                           nullptr, &length, &size, nullptr)) {
    return std::nullopt;
  }
  return length;
}

std::optional<std::string> ReadBody(HINTERNET request, size_t max_bytes) {
  std::string body;
  while (true) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request, &available)) return std::nullopt;
    if (available == 0) return body;
    if (body.size() + available > max_bytes) return std::nullopt;
    const size_t start = body.size();
    body.resize(start + available);
    DWORD read = 0;
    if (!WinHttpReadData(request, body.data() + start, available, &read)) return std::nullopt;
    body.resize(start + read);
    if (read == 0) return body;
  }
}

}  // namespace

std::optional<std::string> Download(const std::wstring& url, size_t max_bytes) {
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  parts.dwHostNameLength = static_cast<DWORD>(-1);
  parts.dwUrlPathLength = static_cast<DWORD>(-1);
  parts.dwExtraInfoLength = static_cast<DWORD>(-1);
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return std::nullopt;
  const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
  std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
  path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
  const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
  if (!secure && host != L"localhost") return std::nullopt;

  const UniqueInternet session(WinHttpOpen(L"Sill", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session) return std::nullopt;
  WinHttpSetTimeouts(session.get(), kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);
  DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
  WinHttpSetOption(session.get(), WINHTTP_OPTION_DECOMPRESSION, &decompression,
                   sizeof(decompression));
  const UniqueInternet connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
  if (!connection) return std::nullopt;
  const UniqueInternet request(WinHttpOpenRequest(
      connection.get(), L"GET", path.empty() ? L"/" : path.c_str(), nullptr, WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
  // The default redirect policy never goes from https to http.
  DWORD no_cookies = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
  if (!request ||
      !WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &no_cookies,
                        sizeof(no_cookies)) ||
      !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA,
                          0, 0, 0) ||
      !WinHttpReceiveResponse(request.get(), nullptr) || StatusOf(request.get()) != 200) {
    return std::nullopt;
  }
  const auto expected = LengthOf(request.get());
  if (expected && *expected > max_bytes) return std::nullopt;
  return ReadBody(request.get(), max_bytes);
}

}  // namespace sill
