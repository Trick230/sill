// Colours and sizes. Follows the Windows app theme.
#pragma once

#include <windows.h>

namespace sill {

struct Theme {
  bool dark = false;
  COLORREF background = 0;  // column and blank page
  COLORREF surface = 0;     // field
  COLORREF hover = 0;
  COLORREF selected = 0;
  COLORREF border = 0;
  COLORREF divider = 0;  // between the column and the page
  COLORREF text = 0;
  COLORREF text_muted = 0;

  static Theme System();
};

// Sizes in device-independent pixels.
namespace metrics {
inline constexpr int kSidebarWidth = 232;
inline constexpr int kCaptionHeight = 40;
inline constexpr int kCaptionButtonWidth = 34;
inline constexpr int kRowHeight = 34;
inline constexpr int kRowGap = 2;
inline constexpr int kMargin = 8;
inline constexpr int kRadius = 7;
inline constexpr int kResizeBorder = 6;
inline constexpr int kFieldHeight = 48;
inline constexpr int kFieldMaxWidth = 600;
}  // namespace metrics

inline int Scale(int value, UINT dpi) { return MulDiv(value, static_cast<int>(dpi), 96); }

}  // namespace sill
