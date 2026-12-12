// Text between Sill and CEF. A std::wstring holds UTF-16 units here also on Linux (core/utf.h), and
// CefString holds them too, so units are copied one by one: CefString's own wide conversions
// would take a wchar_t as a code point.
#pragma once

#include <string>
#include <type_traits>

#include "include/internal/cef_string.h"

namespace sill {

static_assert(std::is_same_v<CefString, CefStringUTF16>);

inline CefString ToCef(const std::wstring& text) {
  std::u16string units;
  units.reserve(text.size());
  for (const wchar_t unit : text) units.push_back(static_cast<char16_t>(unit));
  CefString result;
  result.FromString16(units);
  return result;
}

inline std::wstring FromCef(const CefString& text) {
  const char16_t* units = text.c_str();
  const size_t length = text.length();
  std::wstring result;
  result.reserve(length);
  for (size_t i = 0; i < length; ++i) result.push_back(static_cast<wchar_t>(units[i]));
  return result;
}

}  // namespace sill
