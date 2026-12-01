#include "core/site_zoom.h"

#include "test.h"

using namespace sill;

TEST(ZoomIsKeptForEachSite) {
  SiteZoom zoom;
  CHECK(zoom.Of(L"a.example") == 1);
  CHECK(zoom.Set(L"a.example", 1.5));
  CHECK(!zoom.Set(L"a.example", 1.5));
  CHECK(zoom.Set(L"localhost:80", 0.67));
  CHECK(!zoom.Set(L"", 2));
  CHECK(!zoom.Set(L"a.example", 50));
  const SiteZoom again = SiteZoom::Decode(zoom.Encode());
  CHECK(again.Of(L"a.example") == 1.5);
  CHECK(again.Of(L"localhost:80") == 0.67);
  CHECK(zoom.Set(L"a.example", 1));
  CHECK(zoom.Encode() == "67 localhost:80\n");
}

TEST(ZoomThatCannotBeReadIsLeftOut) {
  const SiteZoom zoom = SiteZoom::Decode("x a\n150\n9999 b\n\n125 c\r\n110 d");
  CHECK(zoom.Of(L"a") == 1);
  CHECK(zoom.Of(L"b") == 1);
  CHECK(zoom.Of(L"d") == 1.1);
}
