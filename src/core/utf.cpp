#include "core/utf.h"

#include <cstdint>

namespace sill {
namespace {

constexpr char32_t kReplacement = 0xFFFD;

bool IsHighSurrogate(char32_t c) { return c >= 0xD800 && c <= 0xDBFF; }
bool IsLowSurrogate(char32_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

void AppendUtf8(char32_t c, std::string& out) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | (c >> 6));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    out += static_cast<char>(0xE0 | (c >> 12));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (c >> 18));
    out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

void AppendUtf16(char32_t c, std::wstring& out) {
  if (c < 0x10000) {
    out += static_cast<wchar_t>(c);
  } else {
    c -= 0x10000;
    out += static_cast<wchar_t>(0xD800 + (c >> 10));
    out += static_cast<wchar_t>(0xDC00 + (c & 0x3FF));
  }
}

// Decodes one code point at `i` and advances past it.
char32_t DecodeUtf8(std::string_view text, size_t& i) {
  const auto lead = static_cast<uint8_t>(text[i++]);
  if (lead < 0x80) return lead;
  int extra = 0;
  char32_t min = 0;
  char32_t c = 0;
  if ((lead & 0xE0) == 0xC0) {
    extra = 1, min = 0x80, c = lead & 0x1F;
  } else if ((lead & 0xF0) == 0xE0) {
    extra = 2, min = 0x800, c = lead & 0x0F;
  } else if ((lead & 0xF8) == 0xF0) {
    extra = 3, min = 0x10000, c = lead & 0x07;
  } else {
    return kReplacement;
  }
  for (; extra > 0; --extra) {
    if (i >= text.size() || (static_cast<uint8_t>(text[i]) & 0xC0) != 0x80) return kReplacement;
    c = (c << 6) | (static_cast<uint8_t>(text[i++]) & 0x3F);
  }
  const bool valid = c >= min && c <= 0x10FFFF && !IsHighSurrogate(c) && !IsLowSurrogate(c);
  return valid ? c : kReplacement;
}

// The UTF-8 size of the code point at `i`, and how many units it takes. A lone surrogate is the
// replacement character, as in ToUtf8.
size_t CodePointSize(std::wstring_view text, size_t i, size_t& units) {
  const auto c = static_cast<char32_t>(text[i]);
  units = 1;
  if (IsHighSurrogate(c) && i + 1 < text.size() &&
      IsLowSurrogate(static_cast<char32_t>(text[i + 1]))) {
    units = 2;
    return 4;
  }
  if (IsHighSurrogate(c) || IsLowSurrogate(c)) return 3;
  return c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
}

}  // namespace

std::string ToUtf8(std::wstring_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    char32_t c = static_cast<char32_t>(text[i]);
    if (IsHighSurrogate(c) && i + 1 < text.size() &&
        IsLowSurrogate(static_cast<char32_t>(text[i + 1]))) {
      c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<char32_t>(text[++i]) - 0xDC00u);
    } else if (IsHighSurrogate(c) || IsLowSurrogate(c)) {
      c = kReplacement;
    }
    AppendUtf8(c, out);
  }
  return out;
}

std::wstring FromUtf8(std::string_view text) {
  std::wstring out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) AppendUtf16(DecodeUtf8(text, i), out);
  return out;
}

size_t Utf8Size(std::wstring_view text) {
  size_t bytes = 0;
  for (size_t i = 0; i < text.size();) {
    size_t units = 0;
    bytes += CodePointSize(text, i, units);
    i += units;
  }
  return bytes;
}

size_t UnitsIn(std::wstring_view text, size_t utf8_bytes) {
  size_t bytes = 0;
  size_t i = 0;
  while (i < text.size()) {
    size_t units = 0;
    const size_t size = CodePointSize(text, i, units);
    if (bytes + size > utf8_bytes) break;
    bytes += size;
    i += units;
  }
  return i;
}

}  // namespace sill
