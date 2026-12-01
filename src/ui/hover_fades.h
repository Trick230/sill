// The lit backgrounds of what lies under the pointer, each fading in and out. Whoever owns them
// decides when time passes.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>

#include "core/motion.h"

namespace sill {

// The seconds since the last call, at most a stall's worth; 0 at the first. `last` is the counter
// at that call.
inline float SecondsSince(LONGLONG& last) {
  static const LONGLONG frequency = [] {
    LARGE_INTEGER value;
    QueryPerformanceFrequency(&value);
    return std::max<LONGLONG>(value.QuadPart, 1);
  }();
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const LONGLONG before = std::exchange(last, now.QuadPart);
  if (before == 0) return 0.0f;
  return std::clamp(static_cast<float>(now.QuadPart - before) / static_cast<float>(frequency), 0.0f,
                    0.05f);
}

class HoverFades {
 public:
  // Lights the one with this key and puts out all the others. Key 0 is nothing. Without motion
  // they change at once.
  void Aim(uint64_t key, bool motion) {
    for (auto it = fades_.begin(); it != fades_.end();) {
      if (it->first == key) {
        ++it;
      } else if (motion) {
        it->second.GoTo(false);
        ++it;
      } else {
        it = fades_.erase(it);
      }
    }
    if (key == 0) return;
    Fade& fade = fades_[key];
    if (motion) {
      fade.GoTo(true);
    } else {
      fade.Snap(true);
    }
  }

  // From 0 to 1; 0 for a key that is not known.
  float Of(uint64_t key) const {
    const auto it = fades_.find(key);
    return it == fades_.end() ? 0.0f : it->second.value();
  }

  // True while any of them moves.
  bool Step(float seconds) {
    bool moving = false;
    for (auto it = fades_.begin(); it != fades_.end();) {
      it->second.Step(seconds);
      if (!it->second.moving() && it->second.value() <= 0.0f) {
        it = fades_.erase(it);
      } else {
        moving = moving || it->second.moving();
        ++it;
      }
    }
    return moving;
  }

  void Clear() { fades_.clear(); }

 private:
  std::map<uint64_t, Fade> fades_;
};

}  // namespace sill
