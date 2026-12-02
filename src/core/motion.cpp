#include "core/motion.h"

#include <algorithm>
#include <cmath>

namespace sill {
namespace {

constexpr float kMaxFrame = 0.05f;  // after a stall the motion continues instead of jumping

// The curve of material motion, cubic-bezier(0.4, 0, 0.2, 1): how far along at a share of the time.
float Ease(float time, bool already_moving) {
  // What was moving goes on without first slowing to a stop: ease-out, cubic-bezier(0, 0, 0.2, 1).
  const float x1 = already_moving ? 0.0f : 0.4f;
  constexpr float kX2 = 0.2f;
  const auto bezier = [](float a, float b, float t) {
    const float u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  // The share of the curve whose x is the time, by halving: x only grows.
  float low = 0;
  float high = 1;
  for (int i = 0; i < 20; ++i) {
    const float mid = (low + high) / 2;
    (bezier(x1, kX2, mid) < time ? low : high) = mid;
  }
  return bezier(0, 1, (low + high) / 2);
}

}  // namespace

void Tween::Snap(float value) {
  value_ = from_ = target_ = value;
  elapsed_ = 0;
  moving_ = false;
}

void Tween::GoTo(float target) {
  if (target == target_ && (moving_ || value_ == target)) return;
  turned_ = moving_;
  from_ = value_;
  target_ = target;
  elapsed_ = 0;
  moving_ = value_ != target_;
}

void Tween::Step(float seconds, TweenSpec spec) {
  if (!moving_) return;
  elapsed_ += std::clamp(seconds, 0.0f, kMaxFrame);
  if (elapsed_ >= spec.seconds) {
    Snap(target_);
    return;
  }
  value_ = from_ + (target_ - from_) * Ease(elapsed_ / spec.seconds, turned_);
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
