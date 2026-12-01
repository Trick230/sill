// The beat of every animation: once for each frame of the screen, as often as it refreshes. Timers
// of Windows stop at 64 a second. Nothing runs while nothing moves.
#pragma once

#include <windows.h>

#include <cstdint>

namespace sill {

class FrameClock {
 public:
  // From now the window gets WM_TIMER with `id` at each frame, and is drawn right after it. Only
  // for the UI thread, as the rest.
  static void Start(HWND hwnd, UINT_PTR id);
  static void Stop(HWND hwnd, UINT_PTR id);

  // Since the frame before, and at most a stall's worth.
  static float Seconds();
  // How many there were, for the tests.
  static uint64_t frames();
};

// The opacity of a window that appears, at its next frame.
int FadedIn(int alpha, float seconds_whole);

}  // namespace sill
