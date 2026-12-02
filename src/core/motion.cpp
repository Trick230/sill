#include "core/motion.h"

#include <algorithm>
#include <cmath>

namespace sill {
namespace {

constexpr float kMaxStep = 0.004f;     // keeps the integration stable
constexpr float kMaxFrame = 0.05f;     // after a stall the motion continues instead of jumping
constexpr float kRestDistance = 0.3f;  // pixels
constexpr float kRestSpeed = 8.0f;     // pixels per second
constexpr float kTwoPi = 6.2831853f;

}  // namespace

void Spring::Snap(float value) {
  value_ = target_ = value;
  velocity_ = 0;
  moving_ = false;
}

void Spring::GoTo(float target) {
  target_ = target;
  moving_ = moving_ || value_ != target_;
}

void Spring::Push(float velocity) {
  velocity_ += velocity;
  moving_ = true;
}

void Spring::Step(float seconds, SpringSpec spec) {
  if (!moving_) return;
  const float frequency = kTwoPi / spec.response;
  float left = std::clamp(seconds, 0.0f, kMaxFrame);
  while (left > 0) {
    const float dt = std::min(left, kMaxStep);
    left -= dt;
    const float pull = -frequency * frequency * (value_ - target_);
    const float drag = -2 * spec.damping * frequency * velocity_;
    velocity_ += (pull + drag) * dt;
    value_ += velocity_ * dt;
  }
  if (std::abs(value_ - target_) < kRestDistance && std::abs(velocity_) < kRestSpeed) Snap(target_);
}

float Fade::value() const {
  // The same curve both ways, so turning back half-way does not jump.
  const float rest = 1 - progress_;
  return 1 - rest * rest;
}

void Fade::Step(float seconds) {
  const float step = std::clamp(seconds, 0.0f, kMaxFrame) / kQuickSeconds;
  progress_ = target_ > progress_ ? std::min(target_, progress_ + step)
                                  : std::max(target_, progress_ - step);
}

}  // namespace sill
