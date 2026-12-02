// The icons of the interface, drawn from shapes instead of the thin lines of a font.
#pragma once

namespace sill {

// The SVG path of the icon that stands for a glyph of Segoe Fluent Icons, in a box 960 wide that
// goes from -960 to 0 high; nothing for a glyph without one, which the font draws.
const char* IconPath(wchar_t glyph);

// Of the site settings, which Segoe Fluent Icons has no glyph for that fits.
inline constexpr wchar_t kGlyphTune[] = L"";

}  // namespace sill
