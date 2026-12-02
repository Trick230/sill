#include "core/motion.h"

#include "test.h"

using namespace sill;

namespace {

constexpr float kFrame = 1.0f / 60;

// Seconds until the spring rests, or a large number when it never does.
float TimeToRest(Spring& spring, SpringSpec spec, float* highest) {
  float time = 0;
  while (spring.moving() && time < 10) {
    spring.Step(kFrame, spec);
    time += kFrame;
    if (spring.value() > *highest) *highest = spring.value();
  }
  return time;
}

}  // namespace

TEST(SpringArrivesAndRests) {
  for (const SpringSpec spec : {kGlide, kSettle}) {
    Spring spring;
    spring.Snap(0);
    spring.GoTo(100);
    float highest = 0;
    CHECK(TimeToRest(spring, spec, &highest) < 0.45f);
    CHECK(spring.value() == 100);
    CHECK(highest < 100.5f);  // steady: never past where it goes
  }
}

TEST(SpringPushedGoesPastAndComesBack) {
  Spring spring;
  spring.Snap(0);
  spring.Push(-600);
  CHECK(spring.moving());
  float lowest = 0;
  float time = 0;
  while (spring.moving() && time < 10) {
    spring.Step(kFrame, {0.36f, 0.45f});
    time += kFrame;
    if (spring.value() < lowest) lowest = spring.value();
  }
  CHECK(lowest < -10);
  CHECK(time < 2);
  CHECK(spring.value() == 0);
}

TEST(SpringWithoutDistanceDoesNotMove) {
  Spring spring;
  spring.Snap(5);
  spring.GoTo(5);
  CHECK(!spring.moving());
}

TEST(SpringTurnsBackSmoothly) {
  Spring spring;
  spring.Snap(0);
  spring.GoTo(100);
  for (int i = 0; i < 5; ++i) spring.Step(kFrame, kGlide);
  const float before = spring.value();
  spring.GoTo(0);
  CHECK(spring.value() == before);
  float highest = 0;
  CHECK(TimeToRest(spring, kGlide, &highest) < 1);
  CHECK(spring.value() == 0);
}

TEST(SpringSurvivesLongFrames) {
  Spring spring;
  spring.Snap(0);
  spring.GoTo(1000);
  for (int i = 0; i < 100; ++i) spring.Step(5, kGlide);
  CHECK(spring.value() == 1000);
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
