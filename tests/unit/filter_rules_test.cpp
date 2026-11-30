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
  CHECK(Has(Convert("@@||ads.example/ok^\n"), "\"priority\":3,\"action\":{\"type\":\"allow\"}"));
  CHECK(Has(Convert("||ads.example/x$important\n"), "\"priority\":4"));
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
      "/ads[0-9]+/\n||a.example^$popup\n||a.example^$csp\n||a.example^$redirect=google-ima.js\n"
      "/ad.js$domain=google.*\n/ad.js$domain=~google.*\nab\n"
      "||\xC3\xA9.example^\n");
  CHECK(rules.rule_count() == 0);
  CHECK(rules.skipped() == 8);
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

TEST(FilterWholePages) {
  CHECK(Has(Convert("||a.example^$document\n"), "\"resourceTypes\":[\"main_frame\"]"));
  CHECK(Has(Convert("||a.example^$all\n"), "\"main_frame\""));
}

TEST(FilterDomainOfAPageIsThePage) {
  const std::string json = Convert("$csp=child-src 'none',domain=a.example\n");
  CHECK(Has(json, "\"resourceTypes\":[\"main_frame\"],\"requestDomains\":[\"a.example\"]"));
  CHECK(Has(json, "\"resourceTypes\":[\"sub_frame\"],\"initiatorDomains\":[\"a.example\"]"));
}

TEST(FilterTypesLeftOut) {
  CHECK(!Has(Convert("$removeparam=x,~xhr\n"), "xmlhttprequest"));
  CHECK(!Has(Convert("||a.example^$all,~media\n"), "\"media\""));
}

TEST(FilterPopups) {
  FilterRules rules;
  rules.AddList(
      "||a.example^$popup\n||b.example^$popup,third-party\n||c.example^$all\n"
      "||d.example^$popup\n@@||d.example/x$popup,domain=y.example\n@@||z.a.example^$popup\n"
      "||e.example^$popup,domain=x.example\n||f.example^$popup,1p\n");
  CHECK(rules.PopupIndex() ==
        "a.example\t1\nb.example\t3\nc.example\t1\nd.example\t0\nz.a.example\t0\n");
}

TEST(FilterRemovedParameters) {
  const std::string json = Convert("$removeparam=utm_source\n*$removeparam=utm_medium\n");
  CHECK(Has(json, "\"removeParams\":[\"utm_medium\",\"utm_source\"]"));
  CHECK(Has(json, "\"resourceTypes\":[\"main_frame\",\"sub_frame\",\"xmlhttprequest\"]"));
  CHECK(Has(Convert("||a.example^$removeparam=x\n"), "\"urlFilter\":\"||a.example^\""));
  CHECK(Convert("$removeparam=/x/\n$removeparam\n$removeparam=~x\n") == "[]");
}

TEST(FilterParameterExceptions) {
  const std::string json =
      Convert("$removeparam=x\n@@||a.example^$removeparam=x\n@@||b.example/p$removeparam\n");
  CHECK(Has(json, "\"excludedRequestDomains\":[\"a.example\",\"b.example\"]"));
  CHECK(!Has(json, "\"allow\""));
}

TEST(FilterContentSecurityPolicy) {
  const std::string json = Convert("||a.example^$csp=script-src 'self' *.b.example\n");
  CHECK(Has(json, "\"operation\":\"append\",\"value\":\"script-src 'self' *.b.example\""));
  CHECK(Has(json, "\"resourceTypes\":[\"main_frame\",\"sub_frame\"]"));
}

TEST(FilterStandIns) {
  const std::string json = Convert("||a.example/x.js$script,redirect=noopjs:10\n");
  CHECK(Has(json,
            "\"priority\":2,\"action\":{\"type\":\"redirect\",\"redirect\":"
            "{\"extensionPath\":\"/stand-ins/noop.js\"}}"));
  CHECK(Has(Convert("||a.example/x.js$redirect=noopjs\n"), "\"resourceTypes\":[\"script\"]"));
  CHECK(Convert("||a.example/x$websocket,redirect=noopjs\n") == "[]");
  CHECK(Convert("||a.example/x$redirect=unknown.js\n@@||a.example/x$redirect=noopjs\n"
                "||a.example^$document,redirect=noopjs\n") == "[]");
}

TEST(FilterUrlSkips) {
  FilterRules rules;
  rules.AddList(
      "||a.example/out?*$urlskip=?u\n||a.example^$urlskip=?to +https\n"
      "||b.example^$urlskip=?u -base64\n||c.example^$urlskip=?u,domain=x.example\n");
  CHECK(rules.UrlSkipIndex() == "a.example\t/out?*\tu\t0\t^\tto\t1\n");
}
