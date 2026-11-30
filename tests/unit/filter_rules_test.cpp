#include "core/filter_rules.h"

#include "test.h"

using namespace sill;

namespace {

std::string Convert(std::string_view list) {
  FilterRules rules;
  rules.AddList(list);
  return rules.ToJson();
}

bool Has(const std::string& json, std::string_view part) {
  return json.find(part) != std::string::npos;
}

}  // namespace

TEST(FilterManyDomainsShareOneRule) {
  std::string list = "||third.example^$third-party\n";
  for (int i = 0; i < 150; ++i) list += "||ads" + std::to_string(i) + ".example^\r\n";
  FilterRules rules;
  rules.AddList(list);
  CHECK(rules.rule_count() == 2);
  CHECK(rules.domain_count() == 151);
  CHECK(Has(rules.ToJson(), "\"requestDomains\":[\"ads0.example\",\"ads1.example\","));
  CHECK(Has(rules.ToJson(), "\"domainType\":\"thirdParty\""));
}

TEST(FilterFewDomainsAreFoundByAddress) {
  FilterRules rules;
  rules.AddList("||ads.example^\n||track.example^\n");
  CHECK(rules.rule_count() == 2);
  CHECK(Has(rules.ToJson(), "\"urlFilter\":\"||ads.example^\""));
  CHECK(!Has(rules.ToJson(), "requestDomains"));
}

TEST(FilterPatternsAndTypes) {
  const std::string json = Convert("/banner/*$image,script\n");
  CHECK(Has(json, "\"urlFilter\":\"/banner/\""));
  CHECK(Has(json, "\"resourceTypes\":[\"image\",\"script\"]"));
  CHECK(Has(json, "\"type\":\"block\""));
}

TEST(FilterNegatedTypesNeverReachPages) {
  const std::string json = Convert("/banner.$~script\n");
  CHECK(Has(json, "\"excludedResourceTypes\":[\"main_frame\",\"script\"]"));
}

TEST(FilterExceptionsWin) {
  CHECK(Has(Convert("@@||ads.example/ok^\n"), "\"priority\":2,\"action\":{\"type\":\"allow\"}"));
  CHECK(Has(Convert("||ads.example/x$important\n"), "\"priority\":3"));
  CHECK(Has(Convert("@@||site.example^$document\n"), "\"type\":\"allowAllRequests\""));
}

TEST(FilterInitiators) {
  const std::string json = Convert("/ad.js$domain=a.example|~b.a.example\n");
  CHECK(Has(json, "\"initiatorDomains\":[\"a.example\"]"));
  CHECK(Has(json, "\"excludedInitiatorDomains\":[\"b.a.example\"]"));
}

TEST(FilterSkipsWhatItCannotExpress) {
  FilterRules rules;
  rules.AddList(
      "/ads[0-9]+/\n||a.example^$popup\n||a.example^$csp=x\n||a.example^$redirect=noop.js\n"
      "||a.example^$document\n/ad.js$domain=google.*\n/ad.js$domain=~google.*\nab\n"
      "||\xC3\xA9.example^\n");
  CHECK(rules.rule_count() == 0);
  CHECK(rules.skipped() == 9);
}

TEST(FilterIgnoresCommentsAndCosmetics) {
  FilterRules rules;
  rules.AddList(
      "[Adblock Plus 2.0]\n! comment\n##.ad\na.example##.ad\na.example#@#.ad\n"
      "a.example#?#.ad\n\n");
  CHECK(rules.rule_count() == 0);
  CHECK(rules.skipped() == 0);
}

TEST(FilterDollarInsideAddress) {
  CHECK(Has(Convert("/path$/ad.gif\n"), "\"urlFilter\":\"/path$/ad.gif\""));
}

TEST(FilterEscapesJson) {
  CHECK(Has(Convert("/a\"b\\c/\n/a\"b\\cd\n"), "\"urlFilter\":\"/a\\\"b\\\\cd\""));
}

TEST(FilterRuleLimit) {
  std::string list;
  for (size_t i = 0; i < FilterRules::kMaxRules + 10; ++i) {
    list += "/ad" + std::to_string(i) + ".js\n";
  }
  list += "||ads.example^\n";
  FilterRules rules;
  rules.AddList(list);
  CHECK(rules.rule_count() == FilterRules::kMaxRules);
  CHECK(Has(rules.ToJson(), "ads.example"));
  CHECK(!Has(rules.ToJson(), "\"id\":30001,"));
}

TEST(AllowedSites) {
  CHECK(AllowedSitesJson({}) == "[]");
  CHECK(Has(AllowedSitesJson({"a.example"}), "\"requestDomains\":[\"a.example\"]"));
}

TEST(RuleHosts) {
  CHECK(IsRuleHost("a-b.example"));
  CHECK(!IsRuleHost(""));
  CHECK(!IsRuleHost("a..b"));
  CHECK(!IsRuleHost("a\"b"));
  CHECK(!IsRuleHost("A.example"));
}

TEST(FilterRegexesAreSkipped) {
  CHECK(Convert("/ads[0-9]+/$script\n@@/ads[0-9]+/$script\n") == "[]");
}

TEST(FilterRequestConditions) {
  CHECK(Has(Convert("/ad.js$to=a.example\n"), "\"requestDomains\":[\"a.example\"]"));
  CHECK(Has(Convert("/ad.js$denyallow=a.example\n"), "\"excludedRequestDomains\":[\"a.example\"]"));
  CHECK(Has(Convert("/ad.js$method=post\n"), "\"requestMethods\":[\"post\"]"));
  CHECK(Convert("/ad.js$method=get|~get\n") == "[]");
  CHECK(Has(Convert("/ad.js$from=a.example\n"), "\"initiatorDomains\":[\"a.example\"]"));
}

TEST(FilterExceptionsAreWidenedNotLost) {
  CHECK(Has(Convert("@@||a.example/x$script,strict3p\n"), "\"type\":\"allow\""));
  CHECK(Convert("||a.example/x$script,strict3p\n") == "[]");
  CHECK(Convert("@@||a.example^$ghide\n") == "[]");  // not about requests
}

TEST(FilterTakenBack) {
  FilterRules rules;
  rules.AddBadFilters("||a.example/x$third-party,script,badfilter\n");
  rules.AddList("||a.example/x$script,third-party\n||a.example/y$script\n");
  CHECK(rules.rule_count() == 1);
}

TEST(FilterTakenBackUnderAnotherName) {
  FilterRules rules;
  rules.AddBadFilters("||a.example^$3p,badfilter\n||b.example/x$frame,from=c.example,badfilter\n");
  rules.AddList("||a.example^$third-party\n||b.example/x$domain=c.example,subdocument\n");
  CHECK(rules.rule_count() == 0);
}

TEST(FilterConditionalLines) {
  const std::string json = Convert(
      "!#if env_firefox\n/firefox.js\n!#else\n/other.js\n!#endif\n"
      "!#if env_chromium\n/chromium.js\n!#if !env_mobile\n/desktop.js\n!#endif\n!#endif\n"
      "!#if cap_html_filtering\n/html.js\n!#endif\n!#if a && b\n/both.js\n!#endif\n"
      "!#if env_firefox || env_chromium\n/either.js\n!#else\n/neither.js\n!#endif\n");
  CHECK(!Has(json, "firefox") && !Has(json, "/html") && !Has(json, "/both"));
  CHECK(Has(json, "/either") && !Has(json, "/neither"));
  CHECK(Has(json, "/other") && Has(json, "/chromium") && Has(json, "/desktop"));
}
