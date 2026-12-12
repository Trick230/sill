// Colours and sizes. Follows the Windows app theme.
#pragma once

#include <windows.h>

#include "core/settings.h"
#include "ui/metrics.h"

namespace sill {

// A colour that may let the backdrop through.
struct Color {
  BYTE r = 0;
  BYTE g = 0;
  BYTE b = 0;
  BYTE a = 255;

  constexpr Color() = default;
  constexpr Color(BYTE red, BYTE green, BYTE blue, BYTE alpha)
      : r(red), g(green), b(blue), a(alpha) {}
  // An opaque GDI colour.
  constexpr Color(COLORREF color)  // NOLINT: colours convert freely
      : r(static_cast<BYTE>(color)),
        g(static_cast<BYTE>(color >> 8)),
        b(static_cast<BYTE>(color >> 16)) {}
};

// The colour with part of its strength.
constexpr Color Faded(Color color, float strength) {
  return {color.r, color.g, color.b, static_cast<BYTE>(static_cast<float>(color.a) * strength)};
}

struct Theme {
  bool dark = false;
  Color tint;              // over the acrylic backdrop, or over the wallpaper
  bool wallpaper = false;  // Windows draws no acrylic: the wallpaper stands behind the glass
  Color surface;           // address
  Color hover;
  Color selected;
  Color raised;       // the tab in front, as a card over the rest
  Color raised_edge;  // around it
  Color shadow;       // under it, where it can be seen
  Color divider;      // between the column and the page
  Color text;
  Color text_muted;
  Color text_faint;    // there, but not asking for attention
  COLORREF solid = 0;  // where nothing may show through: pages before they load
  COLORREF field = 0;  // on a blank page
  COLORREF field_border = 0;
  Color selection;  // of text

  static Theme From(ThemeChoice choice, bool glass);
};
// Of a space. With no strength for the first one, which is none.
Color SpaceTint(int colour);

// The density the interface is drawn at on a screen of this one, when it is `percent` larger than
// the sizes above.
inline UINT UiDpi(UINT screen_dpi, int percent) {
  return static_cast<UINT>(MulDiv(static_cast<int>(screen_dpi), percent, 100));
}

inline int Scale(int value, UINT dpi) { return MulDiv(value, static_cast<int>(dpi), 96); }

}  // namespace sill
