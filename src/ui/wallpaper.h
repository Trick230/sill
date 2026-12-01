// The wallpaper of the desktop, blurred: what stands behind the glass when the transparency effects
// of Windows are off, as then Windows draws none.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "ui/painter.h"

namespace sill {

class Wallpaper {
 public:
  // Reads it again only when it is another one.
  void Load();
  void Clear();

  // Where the desktop is under the window, in its own pixels.
  void Paint(Painter& painter, HWND hwnd) const;

 private:
  std::wstring path_;
  FILETIME written_{};
  bool loaded_ = false;
  std::vector<uint32_t> pixels_;  // kSide by kSide, however wide the picture is
  float shape_ = 1;               // its width over its height
};

}  // namespace sill
