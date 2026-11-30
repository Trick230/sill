#include "core/url_skip.h"

#include "test.h"

using namespace sill;

TEST(UrlSkipPatterns) {
  CHECK(MatchesPattern("/out?*", "/out?u=1"));
  CHECK(MatchesPattern("^q=", "?q="));
  CHECK(MatchesPattern("/a*b^", "/aXXb"));
  CHECK(MatchesPattern("/a*b", "/abXb"));
  CHECK(!MatchesPattern("/out?*", "/in?u=1"));
  CHECK(!MatchesPattern("/a^b", "/axb"));
  CHECK(MatchesPattern("*", ""));
}

TEST(UrlSkipTargets) {
  const std::string_view index = "a.example\t/out?*\tu\t0\t^\tto\t1\n";
  CHECK(SkipTo(index, "https://www.a.example/out?x=1&u=https%3A%2F%2Fb.example%2Fp%3Fq%3D1") ==
        "https://b.example/p?q=1");
  CHECK(SkipTo(index, "https://a.example/?to=b.example/p") == "https://b.example/p");
  CHECK(SkipTo(index, "https://c.example/out?u=https://b.example/").empty());
  CHECK(SkipTo(index, "https://a.example/other").empty());
}

TEST(UrlSkipRefusesOtherTargets) {
  const std::string_view index = "a.example\t*\tu\t0\n";
  CHECK(SkipTo(index, "https://a.example/?u=javascript:alert(1)").empty());
  CHECK(SkipTo(index, "https://a.example/?u=file:///c:/x").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://a.example/x").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://u%40b.example/").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://b.example/%0d%0ax").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://localhost/").empty());
  CHECK(SkipTo(index, "https://a.example/?u=http://192.168.1.1/").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://b.example@c.example/").empty());
  CHECK(SkipTo(index, "https://a.example@c.example/?u=https://b.example/").empty());
  CHECK(SkipTo(index, "https://a.example/?u=https://b.example/%22+x").empty());
  CHECK(SkipTo("a.example\t*\tu\t1\n", "https://a.example/?u=http://b.example/") ==
        "https://b.example/");
}
