#include "core/scriptlets.h"

#include "core/host_index.h"
#include "test.h"

using namespace sill;

namespace {

std::string Script(std::string_view list, std::string_view host) {
  Scriptlets scripts;
  scripts.AddList(list);
  return CallsFor(scripts.Index(), host);
}

bool Calls(std::string_view list, std::string_view host, std::string_view calls) {
  return Script(list, host) == calls;
}

}  // namespace

TEST(ScriptletsOfASite) {
  const std::string_view list =
      "a.example,b.example##+js(set, x.y, false)\na.example##+js(nostif, adb, 100)\n";
  CHECK(Calls(list, "b.example", "[\"set\",\"x.y\",\"false\"]"));
  CHECK(Calls(list, "www.a.example", "[\"set\",\"x.y\",\"false\"],[\"timeout\",\"adb\",\"100\"]"));
  CHECK(Script(list, "c.example").empty());
  CHECK(Script("", "c.example").empty());
}

TEST(ScriptletsArguments) {
  CHECK(Calls("a.example##+js(acs, a, /x\\,y/)\n", "a.example", "[\"acs\",\"a\",\"/x,y/\"]"));
  CHECK(Calls("a.example##+js(rmnt, script, '\"q\"')\n", "a.example",
              "[\"text\",\"script\",\"\\\"q\\\"\"]"));
  CHECK(Calls("a.example##+js(set, a, '')\n", "a.example", "[\"set\",\"a\",\"''\"]"));
  CHECK(
      Calls("a.example##+js(nostif, \"a, b\", 5)\n", "a.example", "[\"timeout\",\"a, b\",\"5\"]"));
  CHECK(Calls("a.example##+js(acs, x, it's, y)\n", "a.example", "[\"acs\",\"x\",\"it's\",\"y\"]"));
  CHECK(Script("a.example##+js(no-fetch-if)\na.example##+js(aeld, , )\n", "a.example").empty());
  CHECK(Calls("a.example##+js(nowoif)\n", "a.example", "[\"open\"]"));
}

TEST(ScriptletsExceptions) {
  const std::string_view list =
      "a.example##+js(set, x, true)\nb.a.example#@#+js(set, x, true)\n"
      "c.example##+js(set, x, true)\nc.example#@#+js()\nd.example,~e.d.example##+js(nowoif)\n";
  CHECK(!Script(list, "a.example").empty());
  CHECK(Script(list, "b.a.example").empty());
  CHECK(Script(list, "c.example").empty());
  CHECK(!Script(list, "d.example").empty());
  CHECK(Script(list, "e.d.example").empty());
}

TEST(ScriptletsTakenBackEverywhere) {
  CHECK(Script("a.example##+js(nowoif, x)\n#@#+js(nowoif, x)\n", "a.example").empty());
}

TEST(ScriptletsLeftOut) {
  Scriptlets scripts;
  scripts.AddList(
      "a.example##+js(trusted-rpnt, script, a, b)\n##+js(nowoif)\n"
      "www.youtube.com##+js(nowoif)\na.example##.ad\n/x/##+js(nowoif)\n");
  CHECK(scripts.Index().empty());
}

TEST(ScriptletsOfTrustedListsOnly) {
  const std::string_view list =
      "a.example##+js(rpnt, script, ads, none)\na.example##+js(trusted-set, x, json:{\"y\":1})\n"
      "a.example##+js(trusted-click-element, '#b')\na.example##+js(trusted-rpfr, a, b, /x/)\n";
  Scriptlets untrusted;
  untrusted.AddList(list);
  CHECK(untrusted.Index().empty() && untrusted.skipped() == 4);
  Scriptlets trusted;
  trusted.AddList(list, true);
  const std::string script = ScriptFor(trusted.Index(), "a.example");
  CHECK(script.find("[\"rpnt\",\"script\",\"ads\",\"none\"]") != std::string::npos);
  CHECK(script.find("[\"tset\",\"x\",\"json:{\\\"y\\\":1}\"]") != std::string::npos);
  CHECK(script.find("[\"click\",\"#b\"]") != std::string::npos);
  CHECK(script.find("[\"rpfr\",\"a\",\"b\",\"/x/\"]") != std::string::npos);
  // Without what to look for, they would change every script.
  Scriptlets bare;
  bare.AddList("a.example##+js(rpnt, script)\na.example##+js(trusted-prevent-fetch)\n", true);
  CHECK(bare.Index().empty());
}

TEST(ScriptletsForEveryEnding) {
  const std::string_view list = "site.*##+js(nowoif)\n";
  CHECK(!Script(list, "www.site.example").empty());
  CHECK(!Script(list, "site.co.uk").empty());
  CHECK(Script(list, "site.other.example").empty());
  CHECK(Script(list, "other.example").empty());
  CHECK(Script(list, "site").empty());
}

TEST(HostKeys) {
  std::string keys;
  ForEachHostKey("a.b.co.uk", [&](std::string_view key) { keys += std::string(key) + ' '; });
  CHECK(keys == "a.b.co.uk a.b.co.* a.b.* b.co.uk b.co.* b.* co.uk co.* uk ");
  CHECK(IsHostKey("a.*") && IsHostKey("a.example") && !IsHostKey("*") && !IsHostKey("a.*.b"));
}

TEST(ScriptletsDoNotRunTheList) {
  const std::string script = Script("a.example##+js(set, x\"]];alert(1)//, true)\n", "a.example");
  CHECK(script.find("\"x\\\"]];alert(1)//\"") != std::string::npos);
}

TEST(ScriptletsOfMoreKinds) {
  CHECK(Calls("a.example##+js(json-prune, a b, c)\n", "a.example", "[\"prune\",\"a b\",\"c\"]"));
  CHECK(Calls("a.example##+js(nano-sib)\n", "a.example", "[\"quickerEach\"]"));
  CHECK(Script("a.example##+js(noeval-if)\n", "a.example").empty());
}

TEST(ScriptletsOfAWholeSite) {
  Scriptlets scripts;
  scripts.AddList(
      "a.shop.example##+js(set, x, true)\nshop.*##+js(nowoif)\nc.shop.*##+js(noeval)\n"
      "other.example##+js(nowebrtc)\n");
  const std::string script =
      ScriptFor(scripts.Index(), "b.shop.example", {"a.shop.example", "z.test"});
  CHECK(script.find("\"shop.example\":[[\"open\"]]") != std::string::npos);
  CHECK(script.find("\"a.shop.example\":[[\"open\"],[\"set\",\"x\",\"true\"]]") !=
        std::string::npos);
  CHECK(script.find("\"c.shop.example\":[[\"noeval\"],[\"open\"]]") != std::string::npos);
  CHECK(script.find("off=[\"a.shop.example\"]") != std::string::npos);
  CHECK(script.find("other.example") == std::string::npos);
  CHECK(ScriptFor(scripts.Index(), "none.test").empty());
  CHECK(SiteOfHost("a.b.co.uk") == "b.co.uk" && SiteOfHost("localhost") == "localhost" &&
        SiteOfHost("a.b.c.example") == "c.example" && SiteOfHost("10.0.0.1") == "10.0.0.1");
}
