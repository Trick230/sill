// Values that move over time. Pure arithmetic: whoever owns them decides when time passes.
#pragma once

namespace sill {

struct SpringSpec {
  float response;  // seconds of one swing
  float damping;   // 1 does not overshoot
};

// One spring for things that go somewhere, one for things that make room, one length for things
// that appear or leave. The same few everywhere make the interface feel like a single piece.
inline constexpr SpringSpec kGlide{0.34f, 0.82f};
inline constexpr SpringSpec kSettle{0.30f, 0.86f};
inline constexpr float kQuickSeconds = 0.14f;

class Spring {
 public:
  float value() const { return value_; }
  float target() const { return target_; }
  bool moving() const { return moving_; }

  void Snap(float value);
  void GoTo(float target);
  void Push(float velocity);  // a blow, which carries it past where it goes
  void Step(float seconds, SpringSpec spec);

 private:
  float value_ = 0;
  float target_ = 0;
  float velocity_ = 0;
  bool moving_ = false;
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
