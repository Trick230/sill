// Converts Adblock Plus filter lists into declarativeNetRequest rules.
#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct Filter;

// Network filters only. Filters the engine cannot express exactly are skipped, and exceptions are
// widened where they can be, so a conversion does not block more than the lists ask for.
class FilterRules {
 public:
  // The engine guarantees this many rules to an extension.
  static constexpr size_t kMaxRules = 30'000;
  // Of them, those Blocker keeps beside the lists: one of privacy, one of the allowed sites.
  static constexpr size_t kOtherRules = 2;

  // For every list, before the first AddList: the filters that it takes back from all of them.
  void AddBadFilters(std::string_view text);

  void AddList(std::string_view text);

  // JSON array of rules.
  std::string ToJson() const;

  // The rules with a regular expression, in a set of their own: should the engine refuse one of
  // them, it refuses that set and keeps the others.
  std::string RegexJson() const;
  static constexpr size_t kMaxRegexRules = 1000;  // the engine takes no more of them

  // Hosts whose windows are not opened, one per line: "host", a tab, and "3" when only other sites
  // are kept from opening them, otherwise "1". "0" for those that are, though a parent is listed.
  std::string PopupIndex() const;

  // Pages that only lead to another one: for each host, groups of a pattern for what follows it,
  // the parameter that holds the address, and "1" when that comes without its scheme. Read by
  // SkipTo.
  std::string UrlSkipIndex() const;

  size_t rule_count() const;
  size_t skipped() const { return skipped_; }
  size_t domain_count() const;

 private:
  using Exceptions = std::map<std::string, std::set<std::string>>;  // hosts, by what is excepted

  void AddPopup(bool exception, bool third_party, std::string_view host);
  void AddUrlSkip(std::string_view pattern, std::string_view parameter, bool add_https,
                  bool narrowed);
  void AddRule(const std::optional<std::string>& start, const Filter& filter,
               std::string_view pattern);
  void AddModifier(bool csp, const std::string& value, std::string_view pattern,
                   const std::optional<std::string>& start);
  void AddFilter(std::string_view filter);

  // Filters that only name a domain, grouped by everything else they say. One rule holds them all.
  std::map<std::string, std::set<std::string, std::less<>>> domains_by_rule_;
  std::vector<std::string> rules_;                         // without the id
  std::vector<std::string> regex_rules_;                   // likewise
  std::map<std::string, std::set<std::string>> params_;    // removed, by condition
  std::map<std::string, std::set<std::string>> policies_;  // added, by condition
  Exceptions param_exceptions_;
  Exceptions csp_exceptions_;
  std::map<std::string, bool> popups_;  // true when only for other sites
  std::set<std::string, std::less<>> popup_exceptions_;
  std::map<std::string, std::string> url_skips_;
  std::set<std::string> bad_filters_;
  size_t skipped_ = 0;
};

// One rule that turns blocking off on pages of these hosts and their subdomains.
std::string AllowedSitesJson(const std::set<std::string, std::less<>>& hosts);

// Every filter of a list that counts here, cosmetic ones included.
void ForEachFilterLine(std::string_view text,
                       const std::function<void(std::string_view)>& function);

// Lower-case ASCII host that is safe inside a rule.
bool IsRuleHost(std::string_view host);

}  // namespace sill
