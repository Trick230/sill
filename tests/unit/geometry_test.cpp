#include "core/geometry.h"

#include "test.h"

using namespace sill;

TEST(RectKnowsItsSize) {
  constexpr Rect r{10, 20, 110, 70};
  CHECK(r.width() == 100);
  CHECK(r.height() == 50);
  CHECK(r == (Rect{10, 20, 110, 70}));
  CHECK(Rect{}.width() == 0);
}

TEST(PointsAndColoursCompare) {
  CHECK((Point{1, 2} == Point{1, 2}));
  CHECK(!(Point{1, 2} == Point{2, 1}));
  CHECK((Rgb{255, 255, 255} == Rgb{255, 255, 255}));
  CHECK(Rgb{}.r == 0);
}
