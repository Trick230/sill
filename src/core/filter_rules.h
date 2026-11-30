// Converts Adblock Plus filter lists into declarativeNetRequest rules.
#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

// Network filters only. Filters the engine cannot express exactly are skipped rather than
// approximated, so a conversion never blocks more than the list asks for.
class FilterRules {
 public:
  // The engine guarantees this many rules to an extension.
  static constexpr size_t kMaxRules = 30'000;

  void AddList(std::string_view text);

  // JSON array of rules.
  std::string ToJson() const;

  size_t rule_count() const;
  size_t skipped() const { return skipped_; }
  size_t domain_count() const;

 private:
  void AddFilter(std::string_view filter);

  // Filters that only name a domain, grouped by everything else they say. One rule holds them all.
  std::map<std::string, std::set<std::string, std::less<>>> domains_by_rule_;
  std::vector<std::string> rules_;  // without the id
  size_t skipped_ = 0;
};

// One rule that turns blocking off on pages of these hosts and their subdomains.
std::string AllowedSitesJson(const std::set<std::string, std::less<>>& hosts);

// Lower-case ASCII host that is safe inside a rule.
bool IsRuleHost(std::string_view host);

}  // namespace sill
