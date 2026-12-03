#include "core/filter_rules.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <utility>

namespace sill {

// One filter of a list, parsed.
struct Filter {
  bool exception = false;
  bool important = false;
  bool match_case = false;
  bool whole_document = false;
  bool popup = false;
  std::optional<std::string> remove_param;  // empty in an exception for all of them
  std::optional<std::string> csp;           // likewise
  std::string_view stand_in;
  std::string_view url_parameter;  // of "urlskip", where the page to go to is
  bool add_https = false;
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

namespace {

constexpr int kBlockPriority = 1;
constexpr int kRedirectPriority = 2;
constexpr int kAllowPriority = 3;
constexpr int kImportantPriority = 4;

// What a redirect filter asks for, and the file of the extension that stands in for it.
constexpr std::pair<std::string_view, std::string_view> kStandIns[] = {
    {"google-ima.js", "google-ima.js"},
    {"google-ima3", "google-ima.js"},
    {"fingerprint2.js", "fingerprint2.js"},
    {"googlesyndication_adsbygoogle.js", "adsbygoogle.js"},
    {"googlesyndication.com/adsbygoogle.js", "adsbygoogle.js"},
    {"googletagservices_gpt.js", "gpt.js"},
    {"googletagservices.com/gpt.js", "gpt.js"},
    {"googletagmanager_gtm.js", "gtm.js"},
    {"googletagmanager.com/gtm.js", "gtm.js"},
    {"google-analytics_analytics.js", "analytics.js"},
    {"google-analytics.com/analytics.js", "analytics.js"},
    {"google-analytics_ga.js", "analytics.js"},
    {"google-analytics.com/ga.js", "analytics.js"},
    {"amazon_apstag.js", "apstag.js"},
    {"prebid-ads.js", "ads.js"},
    {"noop-1s.mp4", "noop.mp4"},
    {"noopmp4-1s", "noop.mp4"},
    {"noopjson", "noop.json"},
    {"noopvast-2.0", "vast2.xml"},
    {"noop-vast2.xml", "vast2.xml"},
    {"noopvast-3.0", "vast3.xml"},
    {"noop-vast3.xml", "vast3.xml"},
    {"noopvmap-1.0", "vmap.xml"},
    {"noop-vmap1.xml", "vmap.xml"},
    {"noopjs", "noop.js"},
    {"noop.js", "noop.js"},
    {"nooptext", "noop.txt"},
    {"noop.txt", "noop.txt"},
    {"empty", "noop.txt"},
    {"noopcss", "noop.css"},
    {"noop.css", "noop.css"},
    {"noopframe", "noop.html"},
    {"noop.html", "noop.html"},
    {"1x1.gif", "1x1.gif"},
    {"1x1-transparent.gif", "1x1.gif"},
    {"2x2.png", "1x1.gif"},
    {"2x2-transparent.png", "1x1.gif"},
    {"32x32.png", "1x1.gif"},
    {"32x32-transparent.png", "1x1.gif"},
    {"3x2.png", "1x1.gif"},
    {"noopmp3-0.1s", "noop.mp3"},
    {"noop-0.1s.mp3", "noop.mp3"}};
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
  if (!negated && option.starts_with("redirect=")) {
    std::string_view name = option.substr(9);
    name = name.substr(0, name.find(':'));  // the priority
    const auto it =
        std::ranges::find(kStandIns, name, &std::pair<std::string_view, std::string_view>::first);
    if (it == std::end(kStandIns) || filter.exception) return false;
    filter.stand_in = it->second;
    return true;
  }
  if (!negated && option.starts_with("urlskip=?")) {
    std::string_view steps = option.substr(9);
    filter.url_parameter = TakeUntil(steps, ' ');
    while (!steps.empty()) {
      const std::string_view step = TakeUntil(steps, ' ');
      if (step == "+https") {
        filter.add_https = true;
      } else if (step != "-uricomponent") {  // always decoded
        return false;
      }
    }
    return !filter.url_parameter.empty() && !filter.exception;
  }
  if (!negated && option == "popup") return filter.popup = true;
  if (!negated && option == "all") {
    for (const TypeName& type : kTypes) filter.types.emplace(type.rule);
    filter.types.emplace("main_frame");
    return filter.popup = true;
  }
  if (!negated && (option == "removeparam" || option.starts_with("removeparam="))) {
    const std::string_view name = option.substr(std::min(option.size(), size_t{12}));
    const bool plain = std::ranges::all_of(name, [](char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
             c == '_' || c == '-' || c == '.' || c == '%';
    });
    if (!plain || (name.empty() && !filter.exception)) return false;
    filter.remove_param = name;
    return true;
  }
  if (!negated && (option == "csp" || option.starts_with("csp="))) {
    const std::string_view policy = option.substr(std::min(option.size(), size_t{4}));
    const bool plain = std::ranges::all_of(
        policy, [](char c) { return c >= ' ' && c < 0x7F && c != '"' && c != '\\'; });
    if (!plain || (policy.empty() && !filter.exception)) return false;
    filter.csp = policy;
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

// An escape at re[i], a backslash. Moves i to its last character. Letters and digits only in the
// forms that the engine and the lists mean alike; in a class "\b" would be another thing. `value`
// gets the character it stands for, or -1 for a set of them, such as \d.
bool ReadEscape(std::string_view re, size_t& i, bool in_class, int& value) {
  if (++i == re.size()) return false;
  const char c = re[i];
  if (c == 'x') {
    const auto hex = [&](size_t at) {
      return at < re.size() && std::isxdigit(static_cast<unsigned char>(re[at]));
    };
    if (!hex(i + 1) || !hex(i + 2)) return false;
    const auto digit = [](char d) {
      return std::isdigit(static_cast<unsigned char>(d)) ? d - '0' : (d | 0x20) - 'a' + 10;
    };
    value = digit(re[i + 1]) * 16 + digit(re[i + 2]);
    i += 2;
    return value >= ' ' && value <= '~';
  }
  if (c < ' ' || c > '~') return false;
  if (!std::isalnum(static_cast<unsigned char>(c))) {
    value = c;
    return true;
  }
  value = -1;
  const std::string_view known = in_class ? "dDwWsS" : "dDwWsSbB";
  if (known.find(c) != std::string_view::npos) return true;
  value = c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c == 'f' ? '\f' : 0;
  return value != 0;
}

// A class at re[i], an opening bracket. Moves i to its closing one.
bool ReadClass(std::string_view re, size_t& i) {
  size_t j = i + 1;
  if (j < re.size() && re[j] == '^') ++j;
  const size_t first = j;
  // "[]" and "[^]" mean another thing to scripts than to the engine.
  if (j >= re.size() || re[j] == ']') return false;
  int previous = -1;  // the character before, which a range may start from
  for (; j < re.size() && re[j] != ']'; ++j) {
    const char c = re[j];
    if (c < ' ' || c > '~' || c == '[') return false;  // [:alpha:] and the like
    int value = c;
    if (c == '\\' && !ReadEscape(re, j, true, value)) return false;
    if (c == '-' && previous >= 0 && j + 1 < re.size() && re[j + 1] != ']') {
      int last = re[++j];
      if (last == '\\' && (!ReadEscape(re, j, true, last) || last < 0)) return false;
      if (last < previous || last < ' ' || last > '~') return false;
      previous = -1;
      continue;
    }
    if (c == '-' && previous < 0 && j > first && j + 1 < re.size() && re[j + 1] != ']') {
      return false;  // "\d-a": a range to the engine, text to scripts
    }
    previous = value;
  }
  if (j >= re.size()) return false;
  i = j;
  return true;
}

// Whether the engine takes this expression, read as the lists mean it. Only the common forms are
// let through: nothing that only scripts know (looking around, back references, \u), nothing
// doubtful, printable ASCII only. One expression that the engine does not take makes it refuse
// every rule beside it.
bool IsEngineRegex(std::string_view re) {
  constexpr size_t kMaxLength = 400;  // the engine also has a limit on what it compiles to
  constexpr int kMaxRepeat = 1000;    // in {n,m}, and of those inside one another multiplied
  if (re.empty() || re.size() > kMaxLength) return false;
  // For each group open, the most that what is in it repeats; the last is the whole expression.
  std::vector<int> repeats = {1};
  bool atom = false;  // something a quantifier may follow
  int group = 0;      // when that is a group, how much what is in it repeats
  for (size_t i = 0; i < re.size(); ++i) {
    const char c = re[i];
    if (c < ' ' || c > '~') return false;
    int inner = 1;  // of the atom a quantifier follows
    switch (c) {
      case '\\': {
        int value = 0;
        if (!ReadEscape(re, i, false, value)) return false;
        atom = !(value < 0 && (re[i] == 'b' || re[i] == 'B'));
        group = 0;
        continue;
      }
      case '[':
        if (!ReadClass(re, i)) return false;
        atom = true;
        group = 0;
        continue;
      case '(':
        if (i + 1 < re.size() && re[i + 1] == '?') {
          if (i + 2 >= re.size() || re[i + 2] != ':') return false;
          i += 2;
        }
        repeats.push_back(1);
        atom = false;
        continue;
      case ')':
        if (repeats.size() == 1) return false;
        group = repeats.back();
        repeats.pop_back();
        repeats.back() = std::max(repeats.back(), group);
        atom = true;
        continue;
      case '*':
      case '+':
      case '?':
      case '{':
        break;
      case '}':
      case ']':
        return false;  // taken as text by scripts, not always by the engine
      case '/':
        return false;  // the lists escape it: this one ended the expression, and options followed
      case '|':
      case '^':
      case '$':
        atom = false;
        group = 0;
        continue;
      default:
        atom = true;
        group = 0;
        continue;
    }
    // A quantifier.
    if (!atom) return false;
    if (group > 0) inner = group;
    int count = 1;  // what the engine counts of it: the most of {n,m}, the least of {n,}
    if (c == '{') {
      int low = -1;
      int high = -1;
      bool comma = false;
      size_t j = i + 1;
      for (; j < re.size() && re[j] != '}'; ++j) {
        int& number = comma ? high : low;
        if (re[j] == ',' && !comma && low >= 0) {
          comma = true;
        } else if (std::isdigit(static_cast<unsigned char>(re[j]))) {
          number = std::max(number, 0) * 10 + (re[j] - '0');
          if (number > kMaxRepeat) return false;
        } else {
          return false;
        }
      }
      if (j >= re.size() || low < 0 || (high >= 0 && high < low)) return false;
      count = high >= 0 ? high : low;
      i = j;
    }
    if (static_cast<int64_t>(count) * inner > kMaxRepeat) return false;
    repeats.back() = std::max(repeats.back(), count * inner);
    if (i + 1 < re.size() && re[i + 1] == '?') ++i;  // as few as it can
    atom = false;
    group = 0;
  }
  return repeats.size() == 1;
}

// For a page, "domain=" names the page itself, while for the engine it is the page that led to it.
// So the page becomes a filter of its own, on its address.
std::vector<Filter> SplitPage(const Filter& filter) {
  if (filter.exception || !filter.types.contains("main_frame") ||
      (filter.initiators.empty() && filter.excluded_initiators.empty())) {
    return {filter};
  }
  std::vector<Filter> parts;
  Filter rest = filter;
  rest.types.erase("main_frame");
  if (!rest.types.empty()) parts.push_back(rest);
  if (filter.request_domains.empty()) {
    Filter page = filter;
    page.types = {"main_frame"};
    page.third_party.reset();
    page.request_domains = filter.initiators;
    page.excluded_request_domains.insert(filter.excluded_initiators.begin(),
                                         filter.excluded_initiators.end());
    page.initiators.clear();
    page.excluded_initiators.clear();
    parts.push_back(page);
  }
  return parts;
}

// Everything of a rule but its pattern: `{"priority":..,"action":..,"condition":{"k":..`.
// The condition is left open, and starts with a harmless key so that commas are uniform.
std::optional<std::string> RuleStart(const Filter& filter) {
  std::set<std::string> types = filter.types;
  if (filter.popup && types.empty() && !filter.whole_document) return std::nullopt;
  const bool allow_page = filter.whole_document && filter.exception;
  if (allow_page && !types.empty()) return std::nullopt;
  if (filter.whole_document && !allow_page) types.emplace("main_frame");

  const int priority = filter.important           ? kImportantPriority
                       : filter.exception         ? kAllowPriority
                       : !filter.stand_in.empty() ? kRedirectPriority
                                                  : kBlockPriority;
  std::string out = "\"priority\":" + std::to_string(priority) + ",\"action\":{\"type\":\"";
  if (!filter.stand_in.empty()) {
    out += "redirect\",\"redirect\":{\"extensionPath\":\"/stand-ins/";
    out += filter.stand_in;
    out += "\"}";
  } else {
    out += allow_page ? "allowAllRequests" : filter.exception ? "allow" : "block";
    out += '"';
  }
  out += "},\"condition\":{\"isUrlFilterCaseSensitive\":";
  out += filter.match_case ? "true" : "false";
  if (allow_page) types = {"main_frame", "sub_frame"};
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

// The host of "||host", whatever follows, or empty.
std::string_view HostOf(std::string_view pattern) {
  if (!pattern.starts_with("||")) return {};
  const std::string_view host = pattern.substr(2, pattern.find_first_of("^/*", 2) - 2);
  return IsRuleHost(host) ? host : std::string_view();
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
  if (!filter.url_parameter.empty()) {
    const bool narrowed = filter.third_party || !filter.initiators.empty() ||
                          !filter.excluded_initiators.empty() || !filter.request_domains.empty() ||
                          !filter.excluded_request_domains.empty() || !filter.methods.empty() ||
                          !filter.excluded_methods.empty() || filter.match_case;
    AddUrlSkip(pattern, filter.url_parameter, filter.add_https, narrowed);
    return;
  }
  if (!filter.stand_in.empty()) {
    // For what it can stand in for only. A socket would be let through.
    constexpr std::pair<std::string_view, std::string_view> kKinds[] = {
        {".js", "script"},          {".css", "stylesheet"},      {".html", "sub_frame"},
        {".gif", "image"},          {".mp3", "media"},           {".mp4", "media"},
        {".txt", "xmlhttprequest"}, {".json", "xmlhttprequest"}, {".xml", "xmlhttprequest"}};
    if (filter.types.empty()) {
      for (const auto& [suffix, type] : kKinds) {
        if (filter.stand_in.ends_with(suffix)) filter.types.emplace(type);
      }
    }
    filter.types.erase("websocket");
    if (filter.types.empty()) {
      ++skipped_;
      return;
    }
  }
  // A page is never replaced.
  if (!filter.stand_in.empty() && (filter.whole_document || filter.types.contains("main_frame"))) {
    ++skipped_;
    return;
  }
  if (filter.popup) {
    const bool narrowed = filter.third_party == false || !filter.initiators.empty() ||
                          !filter.excluded_initiators.empty() || !filter.request_domains.empty() ||
                          !filter.excluded_request_domains.empty();
    AddPopup(filter.exception, filter.third_party == true,
             filter.exception ? HostOf(pattern)
             : narrowed       ? std::string_view()
                              : DomainOnly(pattern));
  }
  // What an option leaves out of those it adds.
  const auto leave_out = [&filter] {
    for (const std::string& type : filter.excluded_types) filter.types.erase(type);
    filter.excluded_types.clear();
    return !filter.types.empty();
  };
  if (filter.remove_param || filter.csp) {
    const bool csp = filter.csp.has_value();
    const std::string value = csp ? *filter.csp : *filter.remove_param;
    if (filter.exception) {
      // An exception rule would also let through what is blocked, so the host is left out instead.
      Exceptions& exceptions = csp ? csp_exceptions_ : param_exceptions_;
      const std::string_view host = HostOf(pattern);
      if (!host.empty()) exceptions[value].emplace(host);
      exceptions[value].insert(filter.request_domains.begin(), filter.request_domains.end());
      if (pattern.empty() || pattern == "*") {
        exceptions[value].insert(filter.initiators.begin(), filter.initiators.end());
      }
      if (exceptions[value].empty()) ++skipped_;
      return;
    }
    if (filter.types.empty() && !filter.whole_document) {
      filter.types = {"main_frame", "sub_frame"};
      if (!csp) filter.types.emplace("xmlhttprequest");
    }
    if (filter.whole_document) filter.types.emplace("main_frame");
    filter.whole_document = filter.popup = false;
    if (!leave_out()) {
      ++skipped_;
      return;
    }
    for (const Filter& part : SplitPage(filter)) AddModifier(csp, value, pattern, RuleStart(part));
    return;
  }
  if (filter.whole_document && !filter.exception) {
    filter.types.emplace("main_frame");
    filter.whole_document = false;
  }
  if (!filter.types.empty() && !leave_out()) {
    ++skipped_;
    return;
  }
  const bool regex = pattern.size() > 2 && pattern.starts_with('/') && pattern.ends_with('/');
  if (regex) {
    const std::string_view expression = pattern.substr(1, pattern.size() - 2);
    if (!IsEngineRegex(expression)) {
      ++skipped_;
      return;
    }
    for (const Filter& part : SplitPage(filter)) {
      if (const std::optional<std::string> start = RuleStart(part)) {
        regex_rules_.push_back(*start + ",\"regexFilter\":\"" + Escape(expression) + '"');
      } else {
        ++skipped_;
      }
    }
    return;
  }
  if (!IsPrintableAscii(pattern)) {
    ++skipped_;
    return;
  }
  for (const Filter& part : SplitPage(filter)) AddRule(RuleStart(part), part, pattern);
}

void FilterRules::AddRule(const std::optional<std::string>& start, const Filter& filter,
                          std::string_view pattern) {
  if (!start) {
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

void FilterRules::AddPopup(bool exception, bool third_party, std::string_view host) {
  if (host.empty()) return;
  if (exception) {
    popup_exceptions_.emplace(host);
  } else {
    bool& only_third_party = popups_.try_emplace(std::string(host), third_party).first->second;
    only_third_party &= third_party;
  }
}

void FilterRules::AddModifier(bool csp, const std::string& value, std::string_view pattern,
                              const std::optional<std::string>& start) {
  while (pattern.starts_with('*')) pattern.remove_prefix(1);
  while (pattern.ends_with('*')) pattern.remove_suffix(1);
  const bool regex = pattern.size() > 1 && pattern.starts_with('/') && pattern.ends_with('/');
  if (regex || !start || !IsPrintableAscii(pattern) || pattern.starts_with("||*")) {
    ++skipped_;
    return;
  }
  std::string condition = start->substr(start->find(",\"condition\""));
  if (!pattern.empty()) condition += ",\"urlFilter\":\"" + Escape(pattern) + '"';
  (csp ? policies_ : params_)[condition].insert(value);
}

void FilterRules::AddUrlSkip(std::string_view pattern, std::string_view parameter, bool add_https,
                             bool narrowed) {
  const std::string_view host = HostOf(pattern);
  const std::string_view rest = host.empty() ? "" : pattern.substr(2 + host.size());
  const bool plain = std::ranges::all_of(parameter, [](char c) { return c > ' ' && c < 0x7F; });
  if (host.empty() || narrowed || !plain || !IsPrintableAscii(rest)) {
    ++skipped_;
    return;
  }
  std::string& line = url_skips_[std::string(host)];
  line += '\t';
  line += rest.empty() ? "*" : rest;
  line += '\t';
  line += parameter;
  line += add_https ? "\t1" : "\t0";
}

std::string FilterRules::UrlSkipIndex() const {
  std::string out;
  for (const auto& [host, line] : url_skips_) out += host + line + '\n';
  return out;
}

std::string FilterRules::PopupIndex() const {
  std::map<std::string, std::string_view> lines;
  for (const auto& [host, third_party] : popups_) lines[host] = third_party ? "3" : "1";
  for (const std::string& host : popup_exceptions_) lines[host] = "0";
  std::string out;
  for (const auto& [host, kind] : lines) (((out += host) += '\t') += kind) += '\n';
  return out;
}

size_t FilterRules::rule_count() const {
  size_t count = rules_.size() + params_.size() + policies_.size();
  count += std::min(kMaxRegexRules, regex_rules_.size());
  for (const auto& [rule, domains] : domains_by_rule_) {
    count += domains.size() < kMinGroup ? domains.size() : 1;
  }
  return std::min(kMaxRules - kOtherRules, count);
}

size_t FilterRules::domain_count() const {
  size_t count = 0;
  for (const auto& [rule, domains] : domains_by_rule_) count += domains.size();
  return count;
}

std::string FilterRules::ToJson() const {
  std::string out = "[";
  size_t id = 0;
  // What the expressions leave of the rules the engine guarantees.
  const size_t limit = kMaxRules - kOtherRules - std::min(kMaxRegexRules, regex_rules_.size());
  const auto open = [&](std::string_view rule) {
    out += id == 0 ? "{\"id\":" : ",{\"id\":";
    out += std::to_string(++id);
    out += ',';
    out += rule;
  };
  // The domains first: they hold most of the filters, so they are never the ones cut off.
  for (const auto& [rule, domains] : domains_by_rule_) {
    if (domains.size() < kMinGroup) continue;
    if (id == limit) break;
    open(rule);
    AppendList(out, "requestDomains", domains);
    out += "}}";
  }
  for (const auto& [rule, domains] : domains_by_rule_) {
    if (domains.size() >= kMinGroup) continue;
    for (const std::string& domain : domains) {
      if (id == limit) break;
      open(rule);
      out += ",\"urlFilter\":\"||" + domain + "^\"}}";
    }
  }
  const auto modifier = [&](const std::string& condition, const std::string& action,
                            const std::set<std::string>& hosts) {
    if (id == limit) return;
    open("\"priority\":1,\"action\":" + action + condition);
    if (condition.find("\"excludedRequestDomains\"") == std::string::npos) {
      AppendList(out, "excludedRequestDomains", hosts);
    }
    out += "}}";
  };
  const auto hosts_of = [](const Exceptions& exceptions, const std::set<std::string>& values) {
    std::set<std::string> hosts;
    for (const auto& [value, names] : exceptions) {
      if (value.empty() || values.contains(value)) hosts.insert(names.begin(), names.end());
    }
    return hosts;
  };
  for (const auto& [condition, names] : params_) {
    std::string list;
    AppendList(list, "removeParams", names);
    modifier(condition,
             "{\"type\":\"redirect\",\"redirect\":{\"transform\":{\"queryTransform\":{" +
                 list.substr(1) + "}}}}",
             hosts_of(param_exceptions_, names));
  }
  for (const auto& [condition, policies] : policies_) {
    std::string all;
    for (const std::string& policy : policies) all += (all.empty() ? "" : ", ") + policy;
    modifier(condition,
             "{\"type\":\"modifyHeaders\",\"responseHeaders\":[{\"header\":"
             "\"content-security-policy\",\"operation\":\"append\",\"value\":\"" +
                 all + "\"}]}",
             hosts_of(csp_exceptions_, policies));
  }
  for (const std::string& rule : rules_) {
    if (id == limit) break;
    open(rule);
    out += "}}";
  }
  out += ']';
  return out;
}

std::string FilterRules::RegexJson() const {
  // Exceptions first: should some be cut off, it is never them, so nothing is blocked that a list
  // lets through.
  std::vector<const std::string*> ordered;
  for (const bool exceptions : {true, false}) {
    for (const std::string& rule : regex_rules_) {
      const bool allows = rule.find("\"type\":\"allow") != std::string::npos;
      if (allows == exceptions) ordered.push_back(&rule);
    }
  }
  std::string out = "[";
  for (size_t i = 0; i < ordered.size() && i < kMaxRegexRules; ++i) {
    out += i == 0 ? "{\"id\":" : ",{\"id\":";
    out += std::to_string(i + 1) + ',' + *ordered[i] + "}}";
  }
  return out + ']';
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
