#include "core/json_text.h"

namespace sill {
namespace {

constexpr std::wstring_view kDigits = L"0123456789abcdef";
constexpr int kMaxDigits = 15;

// What comes after "name":
std::wstring_view After(std::wstring_view json, std::wstring_view name) {
  const std::wstring key = L'"' + std::wstring(name) + L"\":";
  const size_t found = json.find(key);
  return found == std::wstring_view::npos ? std::wstring_view() : json.substr(found + key.size());
}

int HexValue(wchar_t c) {
  if (c >= L'0' && c <= L'9') return c - L'0';
  if (c >= L'a' && c <= L'f') return c - L'a' + 10;
  return c >= L'A' && c <= L'F' ? c - L'A' + 10 : 0;
}

wchar_t Escaped(wchar_t c) {
  switch (c) {
    case L'n':
      return L'\n';
    case L't':
      return L'\t';
    case L'r':
      return L'\r';
    case L'b':
      return L'\b';
    case L'f':
      return L'\f';
    default:
      return c;
  }
}

}  // namespace

std::wstring ToJsonString(std::wstring_view text) {
  std::wstring out;
  out.reserve(text.size() + text.size() / 8 + 2);
  out += L'"';
  for (const wchar_t c : text) {
    if (c == L'"' || c == L'\\') {
      out += L'\\';
      out += c;
    } else if (c < 0x20 || c == 0x2028 || c == 0x2029) {
      out += L"\\u";
      for (int shift = 12; shift >= 0; shift -= 4) {
        out += kDigits[static_cast<size_t>((c >> shift) & 0xF)];
      }
    } else {
      out += c;
    }
  }
  return out += L'"';
}

std::wstring JsonStringValue(std::wstring_view json, std::wstring_view name) {
  std::wstring_view rest = After(json, name);
  if (!rest.starts_with(L'"')) return {};
  std::wstring out;
  for (size_t i = 1; i < rest.size() && rest[i] != L'"'; ++i) {
    if (rest[i] != L'\\') {
      out += rest[i];
    } else if (++i < rest.size() && rest[i] == L'u' && i + 4 < rest.size()) {
      int value = 0;
      for (size_t digit = 1; digit <= 4; ++digit) value = value * 16 + HexValue(rest[i + digit]);
      out += static_cast<wchar_t>(value);
      i += 4;
    } else if (i < rest.size()) {
      out += Escaped(rest[i]);
    }
  }
  return out;
}

long long JsonNumberValue(std::wstring_view json, std::wstring_view name) {
  const std::wstring_view rest = After(json, name);
  long long value = -1;
  for (int i = 0; i < kMaxDigits && static_cast<size_t>(i) < rest.size(); ++i) {
    const wchar_t c = rest[static_cast<size_t>(i)];
    if (c < L'0' || c > L'9') break;
    value = (value < 0 ? 0 : value) * 10 + (c - L'0');
  }
  return value;
}

}  // namespace sill
