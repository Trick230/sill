#include "core/cosmetic_rules.h"

#include "test.h"

using namespace sill;

namespace {

CosmeticRules Rules(std::string_view list) {
  CosmeticRules rules;
  rules.AddList(list);
  return rules;
}

std::string Site(std::string_view list, std::string_view host) {
  return SiteCss(Rules(list).SiteIndex(), host);
}

}  // namespace

TEST(CosmeticGeneric) {
  CHECK(Rules("##.ad\n##.banner\n").GenericCss() == ".ad,.banner{display:none!important}\n");
  CHECK(Rules("##div[id=\"x\"]\n##.ad\n").GenericCss() ==
        ".ad{display:none!important}\ndiv[id=\"x\"]{display:none!important}\n");
}

TEST(CosmeticGenericLeavesOutExceptions) {
  CHECK(Rules("##.ad\na.example#@#.ad\n").GenericCss().empty());
  CHECK(Rules("##.ad\n~a.example##.banner\n").GenericCss() == ".ad{display:none!important}\n");
}

TEST(CosmeticSites) {
  const std::string_view list = "a.example,b.example##.ad\na.example##.x\nc.example##.y\n";
  CHECK(Site(list, "a.example") == ".ad{display:none!important}\n.x{display:none!important}\n");
  CHECK(Site(list, "www.b.example") == ".ad{display:none!important}\n");
  CHECK(Site(list, "example").empty());
  CHECK(Site(list, "d.example").empty());
  CHECK(Site("", "d.example").empty());
}

TEST(CosmeticSiteExceptions) {
  CHECK(Site("a.example##.ad\nb.a.example#@#.ad\n", "b.a.example").empty());
  CHECK(Site("a.example,~b.a.example##.ad\n", "b.a.example").empty());
  CHECK(!Site("a.example,~b.a.example##.ad\n", "a.example").empty());
}

TEST(CosmeticEveryHostIsFound) {
  std::string list;
  for (int i = 0; i < 300; ++i) list += "h" + std::to_string(i) + ".example##.s\n";
  const std::string index = Rules(list).SiteIndex();
  for (int i = 0; i < 300; ++i) {
    CHECK(!SiteCss(index, "h" + std::to_string(i) + ".example").empty());
  }
  CHECK(SiteCss(index, "h300.example").empty());
}

TEST(CosmeticSkipsWhatIsNotPlainCss) {
  const CosmeticRules rules = Rules(
      "##.a{color:red}\n##.a:has-text(x)\n##+js(set, a, 1)\n##^script\n##.a[style*=\"url(x\"]\n"
      "a.example#?#.x\na.example#$#.x\n");
  CHECK(rules.GenericCss().empty());
  CHECK(rules.SiteIndex().empty());
}

TEST(CosmeticRefusesWhatCouldBreakTheSheet) {
  const CosmeticRules rules = Rules(
      "##.a\xE9\n##a[x=(\n##a[href=\"x]\n##.a)\n##@import \"https://x.example/y.css\";\n"
      "##.a[style=\"URL(x)\"]\n##.a\\\n##-ad\n");
  CHECK(rules.GenericCss().empty());
  CHECK(!Rules("##a[href^=\"(\"]:not(.b)\n").GenericCss().empty());
}

TEST(CosmeticGenericHideTakenBack) {
  CHECK(Rules("@@||a.example^$ghide,badfilter\n").GenericExceptions().empty());
}

TEST(CosmeticGenericHideHosts) {
  CHECK(Rules("@@||a.example^$generichide\n@@||b.example/x$ghide\n@@||c.example^$script\n")
            .GenericExceptions() == "a.example\nb.example\n");
}

TEST(CosmeticScriptIsQuoted) {
  CHECK(StyleScript("a[b='c\\d']{}\n") ==
        "(()=>{const s=new CSSStyleSheet();s.replaceSync('a[b=\\'c\\\\d\\']{}\\n');"
        "document.adoptedStyleSheets.push(s)})()");
}

TEST(CosmeticGenericWithoutClassTestsBefore) {
  CHECK(Rules("##div[class*=\"x\"] > p\n##[class^=\"x\"]~p\n").GenericCss().empty());
  CHECK(!Rules("##div > p[class*=\"x y\"]\n").GenericCss().empty());
  CHECK(!Site("a.example##div[class*=\"x\"] > p\n", "a.example").empty());
}

TEST(CosmeticGenericIsIndexed) {
  CHECK(Rules("##[class^=\"ad\"]\n###x ~ *\n").GenericCss().empty());
  CHECK(!Rules("##a[href^=\"x.y\"]\n").GenericCss().empty());
}

TEST(CosmeticSitesOfEveryEnding) {
  CHECK(!Site("site.*##.ad\n", "www.site.example").empty());
  CHECK(Site("site.*##.ad\nsite.example#@#.ad\n", "site.example").empty());
}
