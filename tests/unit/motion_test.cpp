#include "core/motion.h"

#include <algorithm>

#include "test.h"

using namespace sill;

namespace {

constexpr float kFrame = 1.0f / 60;

// Seconds until it rests, or a large number when it never does.
float TimeToRest(Tween& tween, TweenSpec spec, float* highest) {
  float time = 0;
  while (tween.moving() && time < 10) {
    tween.Step(kFrame, spec);
    time += kFrame;
    if (tween.value() > *highest) *highest = tween.value();
  }
  return time;
}

}  // namespace

TEST(TweenTakesItsTimeAndStopsThere) {
  for (const TweenSpec spec : {kGlide, kSettle}) {
    Tween tween;
    tween.Snap(0);
    tween.GoTo(100);
    float highest = 0;
    CHECK(TimeToRest(tween, spec, &highest) < spec.seconds + 2 * kFrame);
    CHECK(tween.value() == 100);
    CHECK(highest <= 100);  // never past where it goes
  }
}

TEST(TweenIsStraightInTheMiddle) {
  Tween tween;
  tween.Snap(0);
  tween.GoTo(100);
  float last = 0;
  float most = 0;
  for (int i = 0; i < 100 && tween.moving(); ++i) {
    tween.Step(kGlide.seconds / 100, kGlide);
    most = std::max(most, tween.value() - last);
    last = tween.value();
  }
  // Off quickly and gently in: halfway through the time it is well past halfway.
  Tween half;
  half.Snap(0);
  half.GoTo(100);
  for (int i = 0; i < 10; ++i) half.Step(kGlide.seconds / 20, kGlide);
  CHECK(half.value() > 60 && half.value() < 90);
  CHECK(most < 4);  // no jump anywhere
}

TEST(TweenWithoutDistanceDoesNotMove) {
  Tween tween;
  tween.Snap(5);
  tween.GoTo(5);
  CHECK(!tween.moving());
}

TEST(TweenKeepsItsWayWhenAskedAgain) {
  Tween tween;
  tween.Snap(0);
  tween.GoTo(100);
  for (int i = 0; i < 5; ++i) tween.Step(kFrame, kGlide);
  const float before = tween.value();
  tween.GoTo(100);
  tween.Step(kFrame, kGlide);
  CHECK(tween.value() > before);
  float highest = 0;
  CHECK(TimeToRest(tween, kGlide, &highest) < kGlide.seconds);
}

TEST(TweenTurnsBackFromWhereItIs) {
  Tween tween;
  tween.Snap(0);
  tween.GoTo(100);
  for (int i = 0; i < 5; ++i) tween.Step(kFrame, kGlide);
  const float before = tween.value();
  tween.GoTo(0);
  CHECK(tween.value() == before);
  float highest = 0;
  CHECK(TimeToRest(tween, kGlide, &highest) < 1);
  CHECK(tween.value() == 0);
  CHECK(highest <= before);
}

TEST(TweenSurvivesLongFrames) {
  Tween tween;
  tween.Snap(0);
  tween.GoTo(1000);
  for (int i = 0; i < 100; ++i) tween.Step(5, kGlide);
  CHECK(tween.value() == 1000);
}

TEST(FadeTakesItsLength) {
  Fade fade;
  fade.GoTo(true);
  CHECK(fade.moving());
  for (int i = 0; i < 8; ++i) fade.Step(kFrame);
  CHECK(fade.moving());
  fade.Step(kFrame);
  CHECK(!fade.moving());
  CHECK(fade.value() == 1);
  fade.GoTo(false);
  for (int i = 0; i < 20; ++i) fade.Step(kFrame);
  CHECK(fade.value() == 0);
}
