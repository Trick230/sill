// Tells of a press of the mouse anywhere, also in a page, which is of another process. For what is
// open over a page without the focus.
#pragma once

#include <windows.h>

namespace sill {

inline void WatchMouse(HWND hwnd, bool on) {
  constexpr USHORT kGeneric = 1;
  constexpr USHORT kMouse = 2;
  const RAWINPUTDEVICE mouse{
      kGeneric, kMouse, on ? static_cast<DWORD>(RIDEV_INPUTSINK) : static_cast<DWORD>(RIDEV_REMOVE),
      on ? hwnd : nullptr};
  RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
}

// Of WM_INPUT. Where it was pressed is in `point`, of the screen.
inline bool IsPress(HRAWINPUT input, POINT* point) {
  RAWINPUT raw{};
  UINT size = sizeof(raw);
  constexpr USHORT kDown = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN |
                           RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_BUTTON_4_DOWN |
                           RI_MOUSE_BUTTON_5_DOWN;
  return GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) !=
             static_cast<UINT>(-1) &&
         raw.header.dwType == RIM_TYPEMOUSE && (raw.data.mouse.usButtonFlags & kDown) != 0 &&
         GetCursorPos(point) != FALSE;
}

}  // namespace sill
