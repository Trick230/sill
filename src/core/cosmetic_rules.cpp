#include "core/cosmetic_rules.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "core/filter_rules.h"
#include "core/host_index.h"
#include "core/procedural.h"

namespace sill {
namespace {

constexpr size_t kGroup = 64;  // selectors in one rule, which takes half the memory of one each
constexpr std::string_view kHide = "{display:none!important}\n";

std::string_view TakeUntil(std::string_view& rest, char separator) {
  const size_t end = rest.find(separator);
  const std::string_view part = rest.substr(0, end);
  rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  return part;
}

// A class or an id alone: always valid, so it can share a rule.
bool IsSimple(std::string_view selector) {
  if (selector.size() < 2 || (selector[0] != '.' && selector[0] != '#')) return false;
  if (selector[1] >= '0' && selector[1] <= '9') return false;
  if (selector[1] == '-') return false;
  return std::ranges::all_of(selector.substr(1), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
           c == '_';
  });
}

// Nothing is left open that would swallow the rules after it.
bool IsBalanced(std::string_view selector) {
  std::string open;
  char quote = 0;
  for (size_t i = 0; i < selector.size(); ++i) {
    const char c = selector[i];
    if (c == '\\') {
      if (++i == selector.size()) return false;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(' || c == '[') {
      open += c;
    } else if (c == ')' || c == ']') {
      if (open.empty() || open.back() != (c == ')' ? '(' : '[')) return false;
      open.pop_back();
    }
  }
  return quote == 0 && open.empty();
}

// Tests the class attribute of an element before the last one. Any change of a class then makes the
// engine look at the whole page again: five of these cost 44 ms a time with 4000 elements.
bool TestsClassBefore(std::string_view selector) {
  size_t last = 0;
  int depth = 0;
  char quote = 0;
  for (size_t i = 0; i < selector.size(); ++i) {
    const char c = selector[i];
    if (c == '\\') {
      ++i;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(' || c == '[') {
      ++depth;
    } else if (c == ')' || c == ']') {
      --depth;
    } else if (depth == 0 && (c == ' ' || c == '>' || c == '+' || c == '~' || c == ',')) {
      last = i;
    }
  }
  return selector.substr(0, last).find("[class") != std::string_view::npos;
}

// Names a class, an id or a tag in its last part. The engine tests the others on every element: 96
// of them made the first paint of a page with 12000 elements 48 ms later.
bool IsIndexed(std::string_view selector) {
  std::string last;
  int depth = 0;
  char quote = 0;
  for (size_t i = 0; i < selector.size(); ++i) {
    const char c = selector[i];
    if (c == '\\') {
      ++i;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(' || c == '[') {
      ++depth;
    } else if (c == ')' || c == ']') {
      --depth;
    } else if (depth == 0) {
      if (c == ',') return false;  // several selectors, of which only the last would be looked at
      if (c == ' ' || c == '>' || c == '+' || c == '~') {
        last.clear();
      } else {
        last += c;
      }
    }
  }
  if (last.empty()) return false;
  const bool tag = (last[0] >= 'a' && last[0] <= 'z') || (last[0] >= 'A' && last[0] <= 'Z');
  return tag || last.find_first_of(".#") != std::string::npos;
}

// CSS that the list must not be able to write, and what only a script can do.
bool IsPlainSelector(std::string_view selector) {
  constexpr std::string_view kRefused[] = {
      "{",         "}",        "/*",         "url(",           "</",        ":has-text(",
      ":matches-", ":upward(", ":xpath(",    ":remove",        ":style(",   ":others(",
      ":watch-",   ":-abp-",   ":contains(", ":nth-ancestor(", ":min-text", ":if(",
      ":if-not(",  ":shadow",  ":spath("};
  if (selector.empty() || selector.front() == '^' || selector.front() == '+' ||
      selector.front() == '@' || selector.front() == '-') {
    return false;
  }
  std::string lower(selector);
  for (char& c : lower) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  for (const std::string_view part : kRefused) {
    if (lower.find(part) != std::string::npos) return false;
  }
  // The engine refuses a whole extension over a style sheet that is not UTF-8.
  return std::ranges::all_of(selector, [](char c) { return c >= ' ' && c < 0x7F; }) &&
         IsBalanced(selector);
}

// The length of the marker of an element hiding filter: "##", "#@#", or "#?#" and "#@?#" of those
// that need a script. 0 for none.
size_t MarkerLength(std::string_view rest) {
  for (const std::string_view marker : {"##", "#@#", "#?#", "#@?#"}) {
    if (rest.starts_with(marker)) return marker.size();
  }
  return 0;
}

// Position of the marker of an element hiding filter, or npos.
size_t FindMarker(std::string_view line) {
  for (size_t i = line.find('#'); i != std::string_view::npos; i = line.find('#', i + 1)) {
    const std::string_view rest = line.substr(i);
    if (MarkerLength(rest) != 0) return i;
    if (rest.starts_with("#$#") || rest.starts_with("#@")) break;
  }
  return std::string_view::npos;
}

// What a stored selector starts with: a style rule, or a filter for the script.
constexpr char kStyleMark = '$';
constexpr char kProcedureMark = '?';

// The host of "@@||host^$generichide", which may be followed by a path. Empty when it is not one.
std::string_view GenericHideHost(std::string_view line) {
  if (!line.starts_with("@@||")) return {};
  const size_t dollar = line.rfind('$');
  if (dollar == std::string_view::npos) return {};
  std::string_view options = line.substr(dollar + 1);
  bool hides = false;
  bool bad = false;
  while (!options.empty()) {
    const std::string_view option = TakeUntil(options, ',');
    bad |= option == "badfilter";
    hides |=
        option == "generichide" || option == "ghide" || option == "elemhide" || option == "ehide";
  }
  if (!hides || bad) return {};
  const std::string_view pattern = line.substr(4, dollar - 4);
  const std::string_view host = pattern.substr(0, pattern.find_first_of("^/*"));
  return IsRuleHost(host) ? host : std::string_view();
}

}  // namespace

std::string_view FindHost(std::string_view index, std::string_view host) {
  size_t low = 0;
  size_t high = index.size();
  while (low < high) {
    const size_t middle = low + (high - low) / 2;
    const size_t before = index.rfind('\n', middle);
    const size_t start = before == std::string_view::npos || before < low ? low : before + 1;
    const size_t end = std::min(index.find('\n', start), index.size());
    const std::string_view line = index.substr(start, end - start);
    const std::string_view name = line.substr(0, line.find('\t'));
    if (name == host) return line.substr(std::min(name.size() + 1, line.size()));
    if (name < host) {
      low = end + 1;
    } else {
      high = start;
    }
  }
  return {};
}

void CosmeticRules::AddList(std::string_view text) {
  ForEachFilterLine(text, [this](std::string_view line) {
    if (const std::string_view host = GenericHideHost(line); !host.empty()) {
      exception_hosts_.emplace(host);
    } else if (const size_t marker = FindMarker(line); marker != std::string_view::npos) {
      AddFilter(line, marker);
    }
  });
}

void CosmeticRules::AddFilter(std::string_view line, size_t marker) {
  std::string_view hosts = line.substr(0, marker);
  const bool exception = line[marker + 1] == '@';
  const std::string_view selector = line.substr(marker + MarkerLength(line.substr(marker)));
  std::string hide(selector);
  if (!IsPlainSelector(selector)) {
    // Only for the sites they name, as they cost a script.
    if (hosts.empty()) {
      ++skipped_;
      return;
    }
    if (StyleRule(selector, IsPlainSelector)) {
      hide.insert(hide.begin(), kStyleMark);
    } else if (ParseProcedure(selector, IsPlainSelector)) {
      hide.insert(hide.begin(), kProcedureMark);
    } else {
      ++skipped_;
      return;
    }
  }
  const std::string leave = '-' + hide;
  if (hosts.empty()) {
    if (TestsClassBefore(selector) || !IsIndexed(selector)) {
      ++skipped_;
      return;
    }
    (exception ? generic_exceptions_ : generic_).insert(hide);
    return;
  }
  bool wanted = false;
  while (!hosts.empty()) {
    std::string_view host = TakeUntil(hosts, ',');
    const bool excluded = host.starts_with('~');
    if (excluded) host.remove_prefix(1);
    wanted |= !excluded;
    if (!IsHostKey(host)) continue;
    sites_[std::string(host)].insert(excluded != exception ? leave : hide);
  }
  // One sheet serves every page, so it cannot leave a site out.
  if (exception) generic_exceptions_.insert(hide);
  if (!wanted && !exception) ++skipped_;
}

std::string CosmeticRules::GenericCss() const {
  std::string grouped;
  std::string alone;
  size_t in_group = 0;
  for (const std::string& selector : generic_) {
    if (generic_exceptions_.contains(selector)) continue;
    if (!IsSimple(selector)) {
      alone += selector;
      alone += kHide;
      continue;
    }
    if (in_group != 0) grouped += ',';
    grouped += selector;
    if (++in_group == kGroup) {
      grouped += kHide;
      in_group = 0;
    }
  }
  if (in_group != 0) grouped += kHide;
  return grouped + alone;
}

std::string CosmeticRules::SiteIndex() const {
  std::string out;
  for (const auto& [host, selectors] : sites_) {
    out += host;
    for (const std::string& selector : selectors) {
      out += '\t';
      out += selector;
    }
    out += '\n';
  }
  return out;
}

std::string CosmeticRules::GenericExceptions() const {
  std::string out;
  for (const std::string& host : exception_hosts_) out += host + '\n';
  return out;
}

namespace {

// The stored selectors of a host and of its parent domains, without those it leaves alone.
std::set<std::string_view> SiteSelectors(std::string_view index, std::string_view host) {
  std::set<std::string_view> hide;
  std::set<std::string_view> leave;
  ForEachHostKey(host, [&](std::string_view key) {
    std::string_view selectors = FindHost(index, key);
    while (!selectors.empty()) {
      std::string_view selector = TakeUntil(selectors, '\t');
      if (selector.starts_with('-')) {
        leave.insert(selector.substr(1));
      } else {
        hide.insert(selector);
      }
    }
  });
  std::erase_if(hide, [&leave](std::string_view selector) { return leave.contains(selector); });
  return hide;
}

}  // namespace

std::string SiteCss(std::string_view index, std::string_view host) {
  std::string out;
  for (const std::string_view selector : SiteSelectors(index, host)) {
    if (selector.starts_with(kProcedureMark)) continue;
    if (selector.starts_with(kStyleMark)) {
      out += StyleRule(selector.substr(1), IsPlainSelector).value_or("");
      continue;
    }
    out += selector;
    out += kHide;
  }
  return out;
}

std::vector<Procedure> SiteProcedures(std::string_view index, std::string_view host) {
  std::vector<Procedure> out;
  for (const std::string_view selector : SiteSelectors(index, host)) {
    if (!selector.starts_with(kProcedureMark)) continue;
    if (auto procedure = ParseProcedure(selector.substr(1), IsPlainSelector)) {
      out.push_back(std::move(*procedure));
    }
  }
  return out;
}

std::string StyleScript(std::string_view css) {
  std::string out = "(()=>{const s=new CSSStyleSheet();s.replaceSync('";
  for (const char c : css) {
    if (c == '\\' || c == '\'') out += '\\';
    if (c == '\n') {
      out += "\\n";
    } else {
      out += c;
    }
  }
  out += "');document.adoptedStyleSheets.push(s)})()";
  return out;
}

}  // namespace sill
