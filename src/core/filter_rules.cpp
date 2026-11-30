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
// A rule that holds domains and no pattern is tried on every request, while the engine finds one
// with a pattern by the address. So only many domains are worth a rule of their own.
constexpr size_t kMinGroup = 100;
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
  std::set<std::string> request_domains;
  std::set<std::string> excluded_request_domains;
  std::set<std::string> methods;
  std::set<std::string> excluded_methods;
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

// Hosts only. False when they cannot be expressed.
bool ParseRequestDomains(std::string_view value, std::set<std::string>& domains) {
  std::set<std::string> found;
  while (!value.empty()) {
    const std::string_view domain = TakeUntil(value, '|');
    if (!IsRuleHost(domain)) return false;
    found.emplace(domain);
  }
  domains.insert(found.begin(), found.end());
  return !found.empty();
}

bool ParseMethods(std::string_view value, Filter& filter) {
  constexpr std::string_view kMethods[] = {"connect", "delete", "get",  "head",
                                           "options", "patch",  "post", "put"};
  std::set<std::string> wanted;
  std::set<std::string> unwanted;
  while (!value.empty()) {
    std::string_view method = TakeUntil(value, '|');
    const bool excluded = method.starts_with('~');
    if (excluded) method.remove_prefix(1);
    if (std::ranges::find(kMethods, method) == std::end(kMethods)) return false;
    (excluded ? unwanted : wanted).emplace(method);
  }
  for (const std::string& method : unwanted) {
    if (wanted.contains(method)) return false;
  }
  filter.methods = std::move(wanted);
  filter.excluded_methods = std::move(unwanted);
  return true;
}

// Narrows a filter in a way the engine may not know. An exception can ignore it: it then allows
// more, while leaving the exception out would block more than the list asks.
bool IsNarrowing(std::string_view option) {
  constexpr std::string_view kNames[] = {"strict1p", "strict3p", "to",       "denyallow",
                                         "method",   "header",   "ipaddress"};
  return std::ranges::find(kNames, option.substr(0, option.find('='))) != std::end(kNames);
}

// Whether the lines after "!#if" count here. What is not known does not hold.
bool ConditionHolds(std::string_view condition) {
  condition = Trim(condition);
  if (const size_t either = condition.find("||"); either != std::string_view::npos) {
    return ConditionHolds(condition.substr(0, either)) ||
           ConditionHolds(condition.substr(either + 2));
  }
  if (const size_t both = condition.find("&&"); both != std::string_view::npos) {
    return ConditionHolds(condition.substr(0, both)) && ConditionHolds(condition.substr(both + 2));
  }
  const bool negated = condition.starts_with('!');
  if (negated) condition.remove_prefix(1);
  constexpr std::string_view kTrue[] = {"env_chromium", "env_mv3"};
  return (std::ranges::find(kTrue, condition) != std::end(kTrue)) != negated;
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
  if (!negated && option.starts_with("from=")) return ParseInitiators(option.substr(5), filter);
  if (!negated && option.starts_with("to=")) {
    return ParseRequestDomains(option.substr(3), filter.request_domains);
  }
  if (!negated && option.starts_with("denyallow=")) {
    return ParseRequestDomains(option.substr(10), filter.excluded_request_domains);
  }
  if (!negated && option.starts_with("method=")) return ParseMethods(option.substr(7), filter);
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
  AppendList(out, "requestDomains", filter.request_domains);
  AppendList(out, "excludedRequestDomains", filter.excluded_request_domains);
  AppendList(out, "requestMethods", filter.methods);
  AppendList(out, "excludedRequestMethods", filter.excluded_methods);
  return out;
}

// One spelling for options that have several.
std::string OptionName(std::string_view option) {
  constexpr std::pair<std::string_view, std::string_view> kNames[] = {
      {"3p", "third-party"},    {"~3p", "~third-party"},         {"1p", "~third-party"},
      {"~1p", "third-party"},   {"first-party", "~third-party"}, {"~first-party", "third-party"},
      {"frame", "subdocument"}, {"~frame", "~subdocument"},      {"css", "stylesheet"},
      {"~css", "~stylesheet"},  {"xhr", "xmlhttprequest"},       {"~xhr", "~xmlhttprequest"},
      {"doc", "document"}};
  const auto it =
      std::ranges::find(kNames, option, &std::pair<std::string_view, std::string_view>::first);
  if (it != std::end(kNames)) return std::string(it->second);
  if (option.starts_with("from=")) return "domain=" + std::string(option.substr(5));
  return std::string(option);
}

// The filter with its options sorted and without "badfilter", so that spelling does not matter.
std::string Canonical(std::string_view line, bool& badfilter) {
  badfilter = false;
  const size_t dollar = FindOptions(line);
  if (dollar == std::string_view::npos) return std::string(line);
  std::set<std::string> options;
  std::string_view rest = line.substr(dollar + 1);
  while (!rest.empty()) {
    const std::string_view option = TakeUntil(rest, ',');
    if (option == "badfilter") {
      badfilter = true;
    } else {
      options.insert(OptionName(option));
    }
  }
  std::string out(line.substr(0, dollar));
  for (const std::string& option : options) {
    out += '$';
    out += option;
  }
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

void ForEachFilterLine(std::string_view text,
                       const std::function<void(std::string_view)>& function) {
  std::vector<bool> open;  // one for each "!#if" around the line: whether its lines count
  while (!text.empty()) {
    const std::string_view line = Trim(TakeUntil(text, '\n'));
    if (line.starts_with("!#if ")) {
      open.push_back(ConditionHolds(line.substr(5)));
    } else if (line.starts_with("!#else") && !open.empty()) {
      open.back() = !open.back();
    } else if (line.starts_with("!#endif") && !open.empty()) {
      open.pop_back();
    } else if (!line.empty() && line.front() != '!' && line.front() != '[' &&
               std::ranges::find(open, false) == open.end()) {
      function(line);
    }
  }
}

void FilterRules::AddBadFilters(std::string_view text) {
  ForEachFilterLine(text, [this](std::string_view line) {
    if (line.find("badfilter") == std::string_view::npos) return;
    bool bad = false;
    std::string canonical = Canonical(line, bad);
    if (bad) bad_filters_.insert(std::move(canonical));
  });
}

void FilterRules::AddList(std::string_view text) {
  ForEachFilterLine(text, [this](std::string_view line) {
    if (IsCosmetic(line)) return;
    bool bad = false;
    if (!bad_filters_.empty() && bad_filters_.contains(Canonical(line, bad))) return;
    AddFilter(line);
  });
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
      const std::string_view option = TakeUntil(options, ',');
      if (!ParseOption(option, filter) && !(filter.exception && IsNarrowing(option))) {
        ++skipped_;
        return;
      }
    }
  }
  const bool regex = pattern.size() > 1 && pattern.starts_with('/') && pattern.ends_with('/');
  const auto start = RuleStart(filter);
  // One regular expression that the engine does not take makes it refuse every rule.
  if (regex || !start || !IsPrintableAscii(pattern)) {
    ++skipped_;
    return;
  }
  const std::string_view host = DomainOnly(pattern);
  if (!host.empty() && filter.request_domains.empty()) {
    domains_by_rule_[*start].emplace(host);
    return;
  }
  while (pattern.starts_with('*')) pattern.remove_prefix(1);
  while (pattern.ends_with('*')) pattern.remove_suffix(1);
  const bool narrow = !filter.initiators.empty() || !filter.request_domains.empty();
  if ((pattern.size() < kMinPattern && !narrow) || pattern.starts_with("||*")) {
    ++skipped_;
    return;
  }
  std::string rule = *start;
  if (!pattern.empty()) rule += ",\"urlFilter\":\"" + Escape(pattern) + '"';
  rules_.push_back(std::move(rule));
}

size_t FilterRules::rule_count() const {
  size_t count = rules_.size();
  for (const auto& [rule, domains] : domains_by_rule_) {
    count += domains.size() < kMinGroup ? domains.size() : 1;
  }
  return std::min(kMaxRules, count);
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
    if (domains.size() < kMinGroup) continue;
    if (id == kMaxRules) break;
    open(rule);
    AppendList(out, "requestDomains", domains);
    out += "}}";
  }
  for (const auto& [rule, domains] : domains_by_rule_) {
    if (domains.size() >= kMinGroup) continue;
    for (const std::string& domain : domains) {
      if (id == kMaxRules) break;
      open(rule);
      out += ",\"urlFilter\":\"||" + domain + "^\"}}";
    }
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
