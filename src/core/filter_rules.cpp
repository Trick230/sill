#include "core/filter_rules.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace sill {
namespace {

constexpr int kBlockPriority = 1;
constexpr int kAllowPriority = 2;
constexpr int kImportantPriority = 3;
constexpr int kSitePriority = 100;
constexpr size_t kMinPattern = 4;  // shorter ones match too much to be trusted alone

struct TypeName {
  std::string_view filter;
  std::string_view rule;
};

constexpr TypeName kTypes[] = {
    {"script", "script"},
    {"image", "image"},
    {"stylesheet", "stylesheet"},
    {"css", "stylesheet"},
    {"font", "font"},
    {"media", "media"},
    {"object", "object"},
    {"xmlhttprequest", "xmlhttprequest"},
    {"xhr", "xmlhttprequest"},
    {"subdocument", "sub_frame"},
    {"frame", "sub_frame"},
    {"websocket", "websocket"},
    {"ping", "ping"},
    {"other", "other"},
};

struct Filter {
  bool exception = false;
  bool important = false;
  bool match_case = false;
  bool whole_document = false;
  std::optional<bool> third_party;
  std::set<std::string> types;
  std::set<std::string> excluded_types;
  std::set<std::string> initiators;
  std::set<std::string> excluded_initiators;
};

std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
    s.remove_suffix(1);
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  return s;
}

std::string_view TakeUntil(std::string_view& rest, char separator) {
  const size_t end = rest.find(separator);
  const std::string_view part = rest.substr(0, end);
  rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  return part;
}

bool IsPrintableAscii(std::string_view s) {
  return std::ranges::all_of(s, [](char c) { return c > ' ' && c < 0x7F; });
}

bool IsCosmetic(std::string_view line) {
  for (size_t i = line.find('#'); i != std::string_view::npos; i = line.find('#', i + 1)) {
    const std::string_view rest = line.substr(i);
    if (rest.starts_with("##") || rest.starts_with("#@") || rest.starts_with("#?#") ||
        rest.starts_with("#$#")) {
      return true;
    }
  }
  return false;
}

// Position of the '$' that starts the options, or npos.
size_t FindOptions(std::string_view filter) {
  const size_t dollar = filter.rfind('$');
  if (dollar == std::string_view::npos || dollar + 1 == filter.size()) {
    return std::string_view::npos;
  }
  const char first = filter[dollar + 1];
  const bool option_like =
      (first >= 'a' && first <= 'z') || first == '~' || (first >= '0' && first <= '9');
  return option_like ? dollar : std::string_view::npos;
}

// False when the domains cannot be expressed.
bool ParseInitiators(std::string_view value, Filter& filter) {
  bool wanted = false;
  while (!value.empty()) {
    std::string_view domain = TakeUntil(value, '|');
    const bool excluded = domain.starts_with('~');
    if (excluded) domain.remove_prefix(1);
    if (!excluded) wanted = true;
    if (!IsRuleHost(domain)) {
      if (excluded) return false;  // dropping an exclusion would block more than asked
      continue;
    }
    (excluded ? filter.excluded_initiators : filter.initiators).emplace(domain);
  }
  return !wanted || !filter.initiators.empty();
}

// False when the option has no exact equivalent.
bool ParseOption(std::string_view option, Filter& filter) {
  const bool negated = option.starts_with('~');
  if (negated) option.remove_prefix(1);
  if (option == "third-party" || option == "3p") {
    filter.third_party = !negated;
    return true;
  }
  if (option == "first-party" || option == "1p") {
    filter.third_party = negated;
    return true;
  }
  if (!negated && option == "match-case") return filter.match_case = true;
  if (!negated && option == "important") return filter.important = true;
  if (!negated && (option == "document" || option == "doc")) return filter.whole_document = true;
  if (!negated && option.starts_with("domain=")) return ParseInitiators(option.substr(7), filter);
  if (!negated && option == "popup") {
    filter.types.emplace("popup");  // kept out of the rule, see ToTypes
    return true;
  }
  const auto type = std::ranges::find(kTypes, option, &TypeName::filter);
  if (type == std::end(kTypes)) return false;
  (negated ? filter.excluded_types : filter.types).emplace(type->rule);
  return true;
}

void AppendList(std::string& out, std::string_view key, const auto& values) {
  if (values.empty()) return;
  out += ",\"";
  out += key;
  out += "\":[";
  bool first = true;
  for (const auto& value : values) {
    if (!first) out += ',';
    first = false;
    out += '"';
    out += value;
    out += '"';
  }
  out += ']';
}

std::string Escape(std::string_view s) {
  std::string out;
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out;
}

// Everything of a rule but its pattern: `{"priority":..,"action":..,"condition":{"k":..`.
// The condition is left open, and starts with a harmless key so that commas are uniform.
std::optional<std::string> RuleStart(const Filter& filter) {
  std::set<std::string> types = filter.types;
  const bool only_popup = types.erase("popup") > 0 && types.empty();
  if (only_popup) return std::nullopt;
  if (filter.whole_document && (!filter.exception || !types.empty())) return std::nullopt;

  const int priority = filter.important   ? kImportantPriority
                       : filter.exception ? kAllowPriority
                                          : kBlockPriority;
  std::string out = "\"priority\":" + std::to_string(priority) + ",\"action\":{\"type\":\"";
  out += filter.whole_document ? "allowAllRequests" : filter.exception ? "allow" : "block";
  out += "\"},\"condition\":{\"isUrlFilterCaseSensitive\":";
  out += filter.match_case ? "true" : "false";
  if (filter.whole_document) types = {"main_frame", "sub_frame"};
  if (!types.empty()) {
    AppendList(out, "resourceTypes", types);
  } else if (!filter.excluded_types.empty()) {
    std::set<std::string> excluded = filter.excluded_types;
    excluded.emplace("main_frame");  // only excluded by default when nothing else is
    AppendList(out, "excludedResourceTypes", excluded);
  }
  if (filter.third_party) {
    out +=
        *filter.third_party ? ",\"domainType\":\"thirdParty\"" : ",\"domainType\":\"firstParty\"";
  }
  AppendList(out, "initiatorDomains", filter.initiators);
  AppendList(out, "excludedInitiatorDomains", filter.excluded_initiators);
  return out;
}

// The host of "||host^", or empty.
std::string_view DomainOnly(std::string_view pattern) {
  if (!pattern.starts_with("||") || !pattern.ends_with('^')) return {};
  const std::string_view host = pattern.substr(2, pattern.size() - 3);
  return IsRuleHost(host) ? host : std::string_view();
}

}  // namespace

bool IsRuleHost(std::string_view host) {
  if (host.empty() || host.size() > 253 || host.front() == '.' || host.back() == '.' ||
      host.find("..") != std::string_view::npos) {
    return false;
  }
  return std::ranges::all_of(host, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_';
  });
}

void FilterRules::AddList(std::string_view text) {
  while (!text.empty()) {
    const std::string_view line = Trim(TakeUntil(text, '\n'));
    if (line.empty() || line.front() == '!' || line.front() == '[' || IsCosmetic(line)) continue;
    AddFilter(line);
  }
}

void FilterRules::AddFilter(std::string_view line) {
  Filter filter;
  std::string_view pattern = line;
  if (pattern.starts_with("@@")) {
    filter.exception = true;
    pattern.remove_prefix(2);
  }
  if (const size_t dollar = FindOptions(pattern); dollar != std::string_view::npos) {
    std::string_view options = pattern.substr(dollar + 1);
    pattern = pattern.substr(0, dollar);
    while (!options.empty()) {
      if (!ParseOption(TakeUntil(options, ','), filter)) {
        ++skipped_;
        return;
      }
    }
  }
  const bool regex = pattern.size() > 1 && pattern.starts_with('/') && pattern.ends_with('/');
  const auto start = RuleStart(filter);
  if (regex || !start || !IsPrintableAscii(pattern)) {
    ++skipped_;
    return;
  }
  if (const std::string_view host = DomainOnly(pattern); !host.empty()) {
    domains_by_rule_[*start].emplace(host);
    return;
  }
  while (pattern.starts_with('*')) pattern.remove_prefix(1);
  while (pattern.ends_with('*')) pattern.remove_suffix(1);
  const bool narrow = !filter.initiators.empty();
  if ((pattern.size() < kMinPattern && !narrow) || pattern.starts_with("||*")) {
    ++skipped_;
    return;
  }
  std::string rule = *start;
  if (!pattern.empty()) rule += ",\"urlFilter\":\"" + Escape(pattern) + '"';
  rules_.push_back(std::move(rule));
}

size_t FilterRules::rule_count() const {
  return std::min(kMaxRules, domains_by_rule_.size() + rules_.size());
}

size_t FilterRules::domain_count() const {
  size_t count = 0;
  for (const auto& [rule, domains] : domains_by_rule_) count += domains.size();
  return count;
}

std::string FilterRules::ToJson() const {
  std::string out = "[";
  size_t id = 0;
  const auto open = [&](std::string_view rule) {
    out += id == 0 ? "{\"id\":" : ",{\"id\":";
    out += std::to_string(++id);
    out += ',';
    out += rule;
  };
  // The domains first: they hold most of the filters, so they are never the ones cut off.
  for (const auto& [rule, domains] : domains_by_rule_) {
    if (id == kMaxRules) break;
    open(rule);
    AppendList(out, "requestDomains", domains);
    out += "}}";
  }
  for (const std::string& rule : rules_) {
    if (id == kMaxRules) break;
    open(rule);
    out += "}}";
  }
  out += ']';
  return out;
}

std::string AllowedSitesJson(const std::set<std::string, std::less<>>& hosts) {
  if (hosts.empty()) return "[]";
  std::string out = "[{\"id\":1,\"priority\":" + std::to_string(kSitePriority) +
                    ",\"action\":{\"type\":\"allowAllRequests\"},"
                    "\"condition\":{\"resourceTypes\":[\"main_frame\"]";
  AppendList(out, "requestDomains", hosts);
  out += "}}]";
  return out;
}

}  // namespace sill
