#include "core/url_input.h"

#include <cwctype>

#include "core/internal_pages.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr std::wstring_view kWhitespace = L" \t\r\n";

std::wstring_view Trim(std::wstring_view s) {
  const size_t first = s.find_first_not_of(kWhitespace);
  if (first == std::wstring_view::npos) return {};
  return s.substr(first, s.find_last_not_of(kWhitespace) - first + 1);
}

std::wstring PercentEncode(std::wstring_view text) {
  static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
  std::wstring out;
  for (const char ch : ToUtf8(text)) {
    const auto c = static_cast<unsigned char>(ch);
    const bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    if (unreserved) {
      out += static_cast<wchar_t>(c);
    } else {
      out += L'%';
      out += kHex[c >> 4];
      out += kHex[c & 15];
    }
  }
  return out;
}

bool StartsWithNoCase(std::wstring_view s, std::wstring_view lower_prefix) {
  if (s.size() < lower_prefix.size()) return false;
  for (size_t i = 0; i < lower_prefix.size(); ++i) {
    if (static_cast<wchar_t>(std::towlower(static_cast<std::wint_t>(s[i]))) != lower_prefix[i])
      return false;
  }
  return true;
}

}  // namespace

std::optional<std::wstring> ResolveInput(std::wstring_view input, std::wstring_view search) {
  const std::wstring_view s = Trim(input);
  if (s.empty()) return std::nullopt;
  const bool unknown_page =
      StartsWithNoCase(s, L"sill:") && InternalPageOf(s) == InternalPage::kNone;
  if (!unknown_page && s.find_first_of(kWhitespace) == std::wstring_view::npos) {
    if (s.find(L"://") != std::wstring_view::npos || StartsWithNoCase(s, L"about:") ||
        InternalPageOf(s) != InternalPage::kNone) {
      return std::wstring(s);
    }
    const std::wstring_view host = s.substr(0, s.find_first_of(L"/?#"));
    const std::wstring_view name = host.substr(0, host.find(L':'));
    if (name == L"localhost") return L"http://" + std::wstring(s);
    const size_t dot = name.rfind(L'.');
    if (dot != std::wstring_view::npos && dot > 0 && dot + 1 < name.size()) {
      const bool ip = name.find_first_not_of(L"0123456789.") == std::wstring_view::npos;
      return (ip ? L"http://" : L"https://") + std::wstring(s);
    }
  }
  return std::wstring(search) + PercentEncode(s);
}

bool IsWebUrl(std::wstring_view url) {
  return StartsWithNoCase(url, L"http://") || StartsWithNoCase(url, L"https://");
}

std::wstring EditableUrl(std::wstring_view url) {
  constexpr std::wstring_view kScheme = L"https://";
  if (!url.starts_with(kScheme)) return std::wstring(url);
  std::wstring_view shown = url.substr(kScheme.size());
  // The slash of a bare host goes too.
  if (!shown.empty() && shown.find(L'/') == shown.size() - 1) shown.remove_suffix(1);
  const auto back = ResolveInput(shown);
  const bool same = back && (*back == url || *back + L"/" == url);
  return std::wstring(same ? shown : url);
}

std::wstring Host(std::wstring_view url) {
  const size_t scheme = url.find(L"://");
  if (scheme == std::wstring_view::npos) return {};
  std::wstring_view host = url.substr(scheme + 3);
  host = host.substr(0, host.find_first_of(L"/?#"));
  if (const size_t at = host.rfind(L'@'); at != std::wstring_view::npos) host.remove_prefix(at + 1);
  return std::wstring(host);
}

std::wstring DisplayHost(std::wstring_view url) {
  const std::wstring host = Host(url);
  const std::wstring shown = host.starts_with(L"www.") ? host.substr(4) : host;
  return shown.empty() ? std::wstring(url) : shown;
}

}  // namespace sill
