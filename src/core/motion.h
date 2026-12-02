// Values that move over time. Pure arithmetic: whoever owns them decides when time passes.
#pragma once

namespace sill {

struct TweenSpec {
  float seconds;  // from where it is to where it goes, however far
};

// One length for things that go somewhere, one for things that make room, one for things that
// appear or leave. The same few everywhere make the interface feel like a single piece.
inline constexpr TweenSpec kGlide{0.18f};
inline constexpr TweenSpec kSettle{0.18f};
inline constexpr float kQuickSeconds = 0.14f;
// A choice that moves to another place: there is a way between them, and it is short.
inline constexpr TweenSpec kSwitch{0.12f};

// Goes somewhere in a set time: off quickly, straight through the middle, and gently into place.
// Never past it. A new place starts a new way from where it is.
class Tween {
 public:
  float value() const { return value_; }
  float target() const { return target_; }
  bool moving() const { return moving_; }

  void Snap(float value);
  void GoTo(float target);
  void Step(float seconds, TweenSpec spec);

 private:
  float value_ = 0;
  float from_ = 0;
  float target_ = 0;
  float elapsed_ = 0;
  bool moving_ = false;
  bool turned_ = false;  // sent elsewhere while it moved
};

// From 0 to 1 and back, slowing down at the end.
class Fade {
 public:
  float value() const;
  bool moving() const { return progress_ != target_; }

  void Snap(bool on) { progress_ = target_ = on ? 1.0f : 0.0f; }
  void GoTo(bool on) { target_ = on ? 1.0f : 0.0f; }
  void Step(float seconds);

 private:
  float progress_ = 0;
  float target_ = 0;
};

}  // namespace sill
