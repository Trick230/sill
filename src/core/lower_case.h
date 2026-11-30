// Letters in lower case, whatever the locale of the program, which knows ASCII only.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// Latin, Greek and Cyrillic.
constexpr wchar_t LowerCase(wchar_t c) {
  if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c + 32);
  if (c < 0xC0) return c;
  if (c <= 0xDE) return c == 0xD7 ? c : static_cast<wchar_t>(c + 32);
  // In these, capitals and small letters take turns.
  if ((c >= 0x100 && c <= 0x137 && c != 0x130) || (c >= 0x14A && c <= 0x177)) {
    return static_cast<wchar_t>(c | 1);
  }
  if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) {
    return static_cast<wchar_t>(c + (c & 1));
  }
  if (c >= 0x391 && c <= 0x3A9) return static_cast<wchar_t>(c + 32);
  if (c >= 0x410 && c <= 0x42F) return static_cast<wchar_t>(c + 32);
  if (c >= 0x400 && c <= 0x40F) return static_cast<wchar_t>(c + 80);
  return c;
}

inline std::wstring LowerCase(std::wstring_view text) {
  std::wstring out(text);
  for (wchar_t& c : out) c = LowerCase(c);
  return out;
}

}  // namespace sill
