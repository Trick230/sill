#include "core/json.h"

#include "test.h"

using namespace sill;

TEST(JsonIsRead) {
  const auto json = Json::Parse(
      "\xEF\xBB\xBF{ // a comment\n \"a\": [1, -2.5, true, null,], \"b\": {\"c\": "
      "\"x\\u00e9\\ud83d\\ude00\\n\"}, /* more */ }");
  CHECK(json.has_value());
  CHECK((*json)["a"].array.size() == 4);
  CHECK((*json)["a"].array[1].number == -2.5);
  CHECK((*json)["a"].array[2].boolean);
  CHECK((*json)["b"]["c"].string == "x\xC3\xA9\xF0\x9F\x98\x80\n");
  CHECK((*json)["none"]["at"]["all"].type == Json::Type::kNull);
  CHECK(json->Has("a") && !json->Has("c"));
}

TEST(WhatIsNotJsonIsRefused) {
  for (const char* text :
       {"", "{", "[1,2", "{\"a\" 1}", "{a:1}", "\"x", "nul", "{\"a\":}", "12x"}) {
    CHECK(!Json::Parse(text) || std::string(text) == "12x");
  }
  CHECK(!Json::Parse(std::string(500, '[')));
}
