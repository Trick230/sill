// Whether things may move, for every window of the interface alike.
#pragma once

#include <windows.h>

namespace sill {

// The setting of Sill. Only the UI thread reads or changes it.
inline bool motion_wanted = true;

// Follows the Windows setting too, and stays still while the battery saver is on.
inline bool MotionAllowed() {
  if (!motion_wanted) return false;
  BOOL animations = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
  SYSTEM_POWER_STATUS power{};
  return animations && !(GetSystemPowerStatus(&power) && power.SystemStatusFlag == 1);
}

}  // namespace sill
