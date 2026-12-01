#include "core/procedural.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

constexpr size_t kMaxSteps = 8;

struct Operator {
  std::string_view name;  // in the lists
  std::string_view step;  // for the script, or "remove" and "style"
};

constexpr Operator kOperators[] = {
    {"has-text", "text"},
    {"-abp-contains", "text"},
    {"contains", "text"},
    {"upward", "up"},
    {"nth-ancestor", "up"},
    {"matches-css", "css"},
    {"matches-css-before", "css-before"},
    {"matches-css-after", "css-after"},
    {"matches-attr", "attr"},
    {"matches-path", "path"},
    {"min-text-length", "minlen"},
    {"xpath", "xpath"},
    {"remove", "remove"},
    {"style", "style"},
};

const Operator* OperatorAt(std::string_view selector, size_t colon) {
  size_t end = colon + 1;
  while (end < selector.size() && ((selector[end] >= 'a' && selector[end] <= 'z') ||
                                   selector[end] == '-')) {
    ++end;
  }
  if (end >= selector.size() || selector[end] != '(') return nullptr;
  const std::string_view name = selector.substr(colon + 1, end - colon - 1);
  const auto it = std::ranges::find(kOperators, name, &Operator::name);
  return it == std::end(kOperators) ? nullptr : &*it;
}

// The first operator outside brackets and quotes, or npos.
size_t FirstOperator(std::string_view selector) {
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
    } else if (depth == 0 && c == ':' && OperatorAt(selector, i)) {
      return i;
    }
  }
  return std::string_view::npos;
}

// The end of the argument that starts after an opening bracket at `open`: its closing bracket, or
// npos.
size_t ArgumentEnd(std::string_view selector, size_t open) {
  int depth = 1;
  for (size_t i = open + 1; i < selector.size(); ++i) {
    const char c = selector[i];
    if (c == '\\') {
      ++i;
    } else if (c == '(') {
      ++depth;
    } else if (c == ')' && --depth == 0) {
      return i;
    }
  }
  return std::string_view::npos;
}

std::string_view Trim(std::string_view text) {
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  return text;
}

bool IsNumber(std::string_view text, int most) {
  if (text.empty() || text.size() > 6) return false;
  int value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    value = value * 10 + (c - '0');
  }
  return value >= 1 && value <= most;
}

// "property:value!important;" for each, or nothing when one of them is not plain.
std::optional<std::string> Declarations(std::string_view text) {
  std::string lower(text);
  for (char& c : lower) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  for (const std::string_view refused :
       {"url(", "expression", "image", "\\", "{", "}", "[", "]", "/*", "<", "@", "\"", "'"}) {
    if (lower.find(refused) != std::string::npos) return std::nullopt;
  }
  // An open bracket would swallow the rules after it.
  int depth = 0;
  for (const char c : text) {
    depth += c == '(' ? 1 : c == ')' ? -1 : 0;
    if (depth < 0) return std::nullopt;
  }
  if (depth != 0) return std::nullopt;
  std::string out;
  std::string_view rest = text;
  while (!rest.empty()) {
    const size_t end = rest.find(';');
    std::string_view declaration = Trim(rest.substr(0, end));
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
    if (declaration.empty()) continue;
    const size_t colon = declaration.find(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const std::string_view property = Trim(declaration.substr(0, colon));
    std::string_view value = Trim(declaration.substr(colon + 1));
    if (value.size() >= 10) {
      std::string tail(value.substr(value.size() - 10));
      for (char& c : tail) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      }
      if (tail == "!important") value = Trim(value.substr(0, value.size() - 10));
    }
    const bool named = !property.empty() && std::ranges::all_of(property, [](char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
    });
    const bool plain = !value.empty() && std::ranges::all_of(value, [](char c) {
      return c >= ' ' && c < 0x7F && c != '!' && c != ';';
    });
    if (!named || !plain) return std::nullopt;
    out += std::string(property) + ':' + std::string(value) + "!important;";
  }
  if (out.empty()) return std::nullopt;
  return out;
}

void AppendJson(std::string& out, std::string_view text) {
  out += '"';
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (byte < 0x20) {
      constexpr char kHex[] = "0123456789abcdef";
      out += "\\u00";
      out += kHex[byte >> 4];
      out += kHex[byte & 15];
    } else {
      out += c;
    }
  }
  out += '"';
}

// Takes the operators from `at` to the end. False when something else is there.
bool ParseSteps(std::string_view selector, size_t at, Procedure& out,
                bool (*is_plain)(std::string_view)) {
  bool ended = false;  // by an action, which must be last
  while (at < selector.size()) {
    const Operator* op = selector[at] == ':' ? OperatorAt(selector, at) : nullptr;
    if (!op || ended || out.steps.size() == kMaxSteps) return false;
    const size_t open = at + 1 + op->name.size();
    const size_t close = ArgumentEnd(selector, open);
    if (close == std::string_view::npos) return false;
    const std::string_view arg = selector.substr(open + 1, close - open - 1);
    if (std::ranges::any_of(arg, [](char c) { return static_cast<unsigned char>(c) < 0x20; })) {
      return false;
    }
    at = close + 1;
    const std::string_view step = op->step;
    if (step == "remove") {
      if (!Trim(arg).empty()) return false;
      out.action = Procedure::Action::kRemove;
      ended = true;
    } else if (step == "style") {
      const auto style = Declarations(arg);
      if (!style) return false;
      out.action = Procedure::Action::kStyle;
      out.style = *style;
      ended = true;
    } else {
      const std::string_view value = Trim(arg);
      const bool digits = !value.empty() && std::ranges::all_of(value, [](char c) {
        return c >= '0' && c <= '9';
      });
      const bool valid = step == "up"       ? (digits ? IsNumber(value, 255) : is_plain(value))
                         : step == "minlen" ? IsNumber(value, 100000)
                         : step.starts_with("css") ? value.find(':') != std::string_view::npos
                                                   : !value.empty();
      if (!valid) return false;
      // Text, not a /regular expression/: \( stands for (.
      std::string text(value);
      if (step != "xpath" && step != "up" && !value.starts_with('/')) {
        text.clear();
        for (size_t i = 0; i < value.size(); ++i) {
          if (value[i] == '\\' && i + 1 < value.size()) ++i;
          text += value[i];
        }
      }
      out.steps.emplace_back(std::string(step), std::move(text));
    }
  }
  return true;
}

}  // namespace

std::optional<Procedure> ParseProcedure(std::string_view selector,
                                        bool (*is_plain)(std::string_view)) {
  // ":matches-path(/x) .ad": the page first, then what is looked for.
  if (selector.starts_with(":matches-path(")) {
    const size_t close = ArgumentEnd(selector, 13);
    if (close == std::string_view::npos) return std::nullopt;
    const std::string_view rest = Trim(selector.substr(close + 1));
    std::optional<Procedure> out;
    if (FirstOperator(rest) == std::string_view::npos) {
      if (rest.empty() || !is_plain(rest)) return std::nullopt;
      out.emplace();
      out->css = rest;
    } else {
      out = ParseProcedure(rest, is_plain);
    }
    Procedure path;
    if (!out || !ParseSteps(selector.substr(0, close + 1), 0, path, is_plain)) return std::nullopt;
    out->steps.insert(out->steps.begin(), path.steps.front());
    return out;
  }
  const size_t first = FirstOperator(selector);
  if (first == std::string_view::npos) return std::nullopt;
  Procedure out;
  out.css = selector.substr(0, first);
  // ".a :has-text(x)" looks at what is inside .a, not at .a itself.
  const std::string_view trimmed = Trim(out.css);
  if (!trimmed.empty() && (out.css.back() == ' ' || trimmed.back() == '>' ||
                           trimmed.back() == '+' || trimmed.back() == '~')) {
    out.css = std::string(trimmed) + " *";
  } else {
    out.css = trimmed;
  }
  if (!out.css.empty() && !is_plain(out.css)) return std::nullopt;
  if (!ParseSteps(selector, first, out, is_plain)) return std::nullopt;
  if (out.css.empty() && (out.steps.empty() || out.steps.front().first != "xpath")) {
    return std::nullopt;
  }
  return out;
}

std::optional<std::string> StyleRule(std::string_view selector,
                                     bool (*is_plain)(std::string_view)) {
  const auto procedure = ParseProcedure(selector, is_plain);
  if (!procedure || !procedure->steps.empty() || procedure->css.empty() ||
      procedure->action != Procedure::Action::kStyle) {
    return std::nullopt;
  }
  return procedure->css + '{' + procedure->style + "}\n";
}

std::string ProceduralScript(const std::vector<Procedure>& procedures) {
  if (procedures.empty()) return {};
  std::string data = "[";
  for (const Procedure& procedure : procedures) {
    if (data.size() > 1) data += ',';
    data += '[';
    AppendJson(data, procedure.css);
    data += ",[";
    for (size_t i = 0; i < procedure.steps.size(); ++i) {
      if (i > 0) data += ',';
      data += '[';
      AppendJson(data, procedure.steps[i].first);
      data += ',';
      AppendJson(data, procedure.steps[i].second);
      data += ']';
    }
    data += "],";
    AppendJson(data, procedure.action == Procedure::Action::kRemove  ? "remove"
                     : procedure.action == Procedure::Action::kStyle ? "style"
                                                                     : "hide");
    data += ',';
    AppendJson(data, procedure.style);
    data += ']';
  }
  data += ']';
  // Each: the selector, the steps, what is done to what is left, and the style for "style". The
  // page is looked at again when it changes, at most every 150 ms.
  constexpr std::string_view kEngine = R"js(
const pattern = (text, whole) => {
  const regex = /^\/(.+)\/([imsu]*)$/.exec(text);
  if (regex) { try { return new RegExp(regex[1], regex[2]); } catch (e) { return /(?!)/; } }
  const plain = text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  return new RegExp(whole ? '^' + plain + '$' : plain);
};
const computed = (pseudo) => (found, arg) => {
  const colon = arg.indexOf(':');
  const name = arg.slice(0, colon).trim(), value = pattern(arg.slice(colon + 1).trim(), true);
  return found.filter((e) => value.test(getComputedStyle(e, pseudo).getPropertyValue(name)));
};
const steps = {
  text: (found, arg) => { const p = pattern(arg); return found.filter((e) => p.test(e.textContent)); },
  up: (found, arg) => found.map((e) => {
    if (/^\d+$/.test(arg)) { for (let i = +arg; i > 0 && e; i--) e = e.parentElement; return e; }
    return e.parentElement && e.parentElement.closest(arg);
  }),
  css: computed(null), 'css-before': computed('::before'), 'css-after': computed('::after'),
  attr: (found, arg) => {
    const m = /^\s*("?)(.+?)\1\s*(?:=\s*"(.*)"\s*)?$/.exec(arg);
    if (!m) return [];
    const name = pattern(m[2], true), value = m[3] === undefined ? null : pattern(m[3], true);
    return found.filter((e) => [...e.attributes].some((a) => name.test(a.name) && (!value || value.test(a.value))));
  },
  path: (found, arg) => pattern(arg).test(location.pathname + location.search) ? found : [],
  minlen: (found, arg) => found.filter((e) => e.textContent.length >= +arg),
  xpath: (found, arg) => found.flatMap((e) => {
    const out = [];
    try {
      const r = document.evaluate(arg, e, null, XPathResult.ORDERED_NODE_SNAPSHOT_TYPE, null);
      for (let i = 0; i < r.snapshotLength; i++) if (r.snapshotItem(i).nodeType === 1) out.push(r.snapshotItem(i));
    } catch (x) {}
    return out;
  }),
};
// For each filter, what it changed and the style each had before: put back when it no longer matches.
const applied = filters.map(() => new Map());
let delay = 150;
const run = () => {
  queued = false;
  const start = performance.now();
  filters.forEach(([css, chain, action, style], i) => {
    let found;
    try {
      found = css ? [...document.querySelectorAll(css)] : [document];
      for (const [name, arg] of chain) { if (!found.length) break; found = steps[name](found, arg).filter(Boolean); }
    } catch (e) { return; }  // a filter the engine does not take, which leaves the others be
    found = new Set(found);
    for (const [e, before] of applied[i]) {
      if (found.has(e) && e.isConnected) continue;
      applied[i].delete(e);
      try { if (before === null) e.removeAttribute('style'); else e.setAttribute('style', before); } catch (x) {}
    }
    for (const e of found) {
      try {
        if (e === document) continue;
        if (action === 'remove') { e.remove(); continue; }
        if (applied[i].has(e)) continue;
        applied[i].set(e, e.getAttribute('style'));
        if (action === 'style') e.style.cssText += ';' + style;
        else e.style.setProperty('display', 'none', 'important');
      } catch (x) {}
    }
  });
  // A page that changes all the time is looked at less often, as the work grows.
  delay = Math.min(2000, Math.max(150, 20 * (performance.now() - start)));
};
let queued = false;
const later = () => { if (!queued) { queued = true; setTimeout(run, delay); } };
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', run, { once: true });
else run();
new MutationObserver(later).observe(document, { childList: true, subtree: true });
})js";
  return "(() => {\nconst filters = " + data + ";" + std::string(kEngine) + ")();";
}

}  // namespace sill
