// Converts the portable geometry of core to the types of Windows, and back.
#pragma once

#include <windows.h>

#include "core/geometry.h"

namespace sill {

inline RECT ToRECT(const Rect& r) { return {r.left, r.top, r.right, r.bottom}; }
inline Rect ToRect(const RECT& r) { return {r.left, r.top, r.right, r.bottom}; }
inline POINT ToPOINT(const Point& p) { return {p.x, p.y}; }
inline Point ToPoint(const POINT& p) { return {p.x, p.y}; }
inline COLORREF ToCOLORREF(const Rgb& c) { return RGB(c.r, c.g, c.b); }
inline Rgb ToRgb(COLORREF c) {
  return {static_cast<uint8_t>(GetRValue(c)), static_cast<uint8_t>(GetGValue(c)),
          static_cast<uint8_t>(GetBValue(c))};
}

}  // namespace sill
