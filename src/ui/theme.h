// Colours and sizes. Follows the Windows app theme.
#pragma once

#include <windows.h>

#include "core/settings.h"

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
  Color star;         // of a page that is kept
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

// Sizes in device-independent pixels.
namespace metrics {
inline constexpr int kCardGap = 8;
inline constexpr int kCaptionHeight = 46;
inline constexpr int kCaptionButtonWidth = 30;
inline constexpr int kNavButton = 28;
inline constexpr int kAddressHeight = 34;
inline constexpr int kRowHeight = 34;
inline constexpr int kRowGap = 2;
inline constexpr int kRowLead = 10;
inline constexpr int kIcon = 18;
inline constexpr int kMargin = 10;
inline constexpr int kGap = 8;
inline constexpr int kRadius = 9;
inline constexpr int kButtonRadius = 7;
inline constexpr int kResizeBorder = 6;
inline constexpr int kFieldHeight = 50;
inline constexpr int kFieldMaxWidth = 560;
inline constexpr int kFieldRadius = 14;
}  // namespace metrics

// The density the interface is drawn at on a screen of this one, when it is `percent` larger than
// the sizes above.
inline UINT UiDpi(UINT screen_dpi, int percent) {
  return static_cast<UINT>(MulDiv(static_cast<int>(screen_dpi), percent, 100));
}

inline int Scale(int value, UINT dpi) { return MulDiv(value, static_cast<int>(dpi), 96); }

}  // namespace sill
