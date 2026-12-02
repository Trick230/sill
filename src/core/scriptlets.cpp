#include "core/scriptlets.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "core/cosmetic_rules.h"
#include "core/filter_rules.h"
#include "core/host_index.h"
#include "core/scriptlet_library.h"

namespace sill {
namespace {

constexpr char kArgument = '\x1f';  // between the arguments of a call

constexpr std::pair<std::string_view, std::string_view> kNames[] = {
    {"set", "set"},
    {"set-constant", "set"},
    {"aopr", "aopr"},
    {"abort-on-property-read", "aopr"},
    {"aopw", "aopw"},
    {"abort-on-property-write", "aopw"},
    {"acs", "acs"},
    {"acis", "acs"},
    {"abort-current-script", "acs"},
    {"abort-current-inline-script", "acs"},
    {"nowoif", "open"},
    {"window.open-defuser", "open"},
    {"no-window-open-if", "open"},
    {"prevent-window-open", "open"},
    {"rmnt", "text"},
    {"remove-node-text", "text"},
    {"nostif", "timeout"},
    {"no-setTimeout-if", "timeout"},
    {"prevent-setTimeout", "timeout"},
    {"nosiif", "interval"},
    {"no-setInterval-if", "interval"},
    {"prevent-setInterval", "interval"},
    {"aeld", "listener"},
    {"addEventListener-defuser", "listener"},
    {"prevent-addEventListener", "listener"},
    {"no-fetch-if", "fetch"},
    {"prevent-fetch", "fetch"},
    {"no-xhr-if", "xhr"},
    {"prevent-xhr", "xhr"},
};

// Only for trusted lists: these write any text into a page, or act in it.
constexpr std::pair<std::string_view, std::string_view> kTrustedNames[] = {
    {"rpnt", "rpnt"},
    {"replace-node-text", "rpnt"},
    {"trusted-rpnt", "rpnt"},
    {"trusted-replace-node-text", "rpnt"},
    {"trusted-set", "tset"},
    {"trusted-set-constant", "tset"},
    {"trusted-replace-argument", "targ"},
    {"trusted-set-cookie", "tcookie"},
    {"trusted-set-local-storage-item", "tlocal"},
    {"trusted-set-session-storage-item", "tsession"},
    {"trusted-click-element", "click"},
    {"trusted-set-attr", "attr"},
    {"trusted-rpfr", "rpfr"},
    {"trusted-replace-fetch-response", "rpfr"},
    {"trusted-replace-xhr-response", "rpxr"},
    {"trusted-prevent-fetch", "tfetch"},
    {"trusted-prevent-xhr", "txhr"},
};

using Name = std::pair<std::string_view, std::string_view>;

const Name* FindName(std::string_view name, bool trusted) {
  if (const auto* found = std::ranges::find(kNames, name, &Name::first);
      found != std::end(kNames)) {
    return found;
  }
  if (!trusted) return nullptr;
  const auto* found = std::ranges::find(kTrustedNames, name, &Name::first);
  return found == std::end(kTrustedNames) ? nullptr : found;
}

std::string_view Trim(std::string_view s) {
  while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
  while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
  return s;
}

// The arguments of a call. A comma is written "\," inside one, which may be in quotes.
std::vector<std::string> SplitArguments(std::string_view text) {
  std::vector<std::string> out;
  while (true) {
    while (text.starts_with(' ')) text.remove_prefix(1);
    const char quote = text.empty() ? '\0' : text.front();
    if (quote == '"' || quote == '\'' || quote == '`') {
      // Up to the quote that ends the argument, commas included.
      size_t end = text.find(quote, 1);
      while (end != std::string_view::npos) {
        const size_t next = text.find_first_not_of(' ', end + 1);
        if (next == std::string_view::npos || text[next] == ',') break;
        end = text.find(quote, end + 1);
      }
      if (end != std::string_view::npos) {
        std::string value;
        for (size_t i = 1; i < end; ++i) {
          if (text[i] == '\\' && i + 1 < end && text[i + 1] == ',') continue;
          value += text[i];
        }
        out.push_back(value.empty() ? "''" : value);  // an empty text, not an absent argument
        const size_t comma = text.find(',', end + 1);
        if (comma == std::string_view::npos) return out;
        text.remove_prefix(comma + 1);
        continue;
      }
    }
    std::string value;
    size_t i = 0;
    for (; i < text.size() && text[i] != ','; ++i) {
      if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == ',') ++i;
      value += text[i];
    }
    out.emplace_back(Trim(value));
    if (i == text.size()) return out;
    text.remove_prefix(i + 1);
  }
}

// YouTube has a script of its own, which these would fight.
bool IsYouTube(std::string_view host) {
  constexpr std::string_view kSites[] = {"youtube.com", "youtube-nocookie.com", "youtubekids.com"};
  return std::ranges::any_of(kSites, [host](std::string_view site) {
    return host == site || (host.ends_with(site) && host[host.size() - site.size() - 1] == '.');
  });
}

void AppendQuoted(std::string& out, std::string_view text) {
  out += '"';
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  out += '"';
}

}  // namespace

void Scriptlets::AddList(std::string_view text, bool trusted) {
  ForEachFilterLine(text, [this, trusted](std::string_view line) {
    const size_t marker = line.find("#+js(");
    if (marker == std::string_view::npos || !line.ends_with(')')) return;
    const std::string_view before = line.substr(0, marker);
    const std::string_view call = line.substr(marker + 5, line.size() - marker - 6);
    if (before.ends_with("#@")) {
      AddFilter(before.substr(0, before.size() - 2), true, call, trusted);
    } else if (before.ends_with('#')) {
      AddFilter(before.substr(0, before.size() - 1), false, call, trusted);
    }
  });
}

void Scriptlets::AddFilter(std::string_view hosts, bool exception, std::string_view call,
                           bool trusted) {
  std::string entry;
  if (!call.empty()) {
    const std::vector<std::string> arguments = SplitArguments(call);
    const Name* name = FindName(arguments[0], trusted);
    const bool printable = std::ranges::none_of(call, [](char c) { return c >= 0 && c < ' '; });
    if (!name || !printable) {
      ++skipped_;
      return;
    }
    entry = name->second;
    // Without a pattern these would stop everything. The lists use that form to look around.
    const std::string_view kind = name->second;
    const bool needs_pattern = kind == "timeout" || kind == "interval" || kind == "listener" ||
                               kind == "fetch" || kind == "xhr" || kind == "tfetch" ||
                               kind == "txhr";
    bool bare = std::ranges::all_of(arguments.begin() + 1, arguments.end(),
                                    [](const std::string& a) { return a.empty(); });
    // The text to look for comes after the name of the node.
    if (kind == "rpnt") bare = arguments.size() < 3 || arguments[2].empty() || arguments[2] == "''";
    const bool needs_text = needs_pattern || kind == "rpnt";
    if (needs_text && bare) {
      ++skipped_;
      return;
    }
    for (size_t i = 1; i < arguments.size(); ++i) entry += kArgument + arguments[i];
  }
  // "#@#+js()" leaves out all of them.
  const std::string leave = '-' + entry;
  if (entry.empty() && !exception) return;
  if (hosts.empty() && exception) {
    everywhere_left_out_.insert(entry);
    return;
  }
  while (!hosts.empty()) {
    const size_t comma = hosts.find(',');
    std::string_view host = hosts.substr(0, comma);
    hosts = comma == std::string_view::npos ? std::string_view() : hosts.substr(comma + 1);
    const bool excluded = host.starts_with('~');
    if (excluded) host.remove_prefix(1);
    if (!IsHostKey(host) || IsYouTube(host) || (excluded && exception)) {
      ++skipped_;
      continue;
    }
    sites_[std::string(host)].insert(excluded != exception ? leave : entry);
  }
}

std::string Scriptlets::Index() const {
  std::string out;
  for (const auto& [host, calls] : sites_) {
    out += host;
    for (const std::string& call : calls) {
      if (everywhere_left_out_.contains(call)) continue;
      out += '\t';
      out += call;
    }
    out += '\n';
  }
  return out;
}

std::string ScriptFor(std::string_view index, std::string_view host) {
  if (IsYouTube(host)) return {};
  std::set<std::string_view> calls;
  std::set<std::string_view> leave;
  ForEachHostKey(host, [&](std::string_view key) {
    std::string_view line = FindHost(index, key);
    while (!line.empty()) {
      const size_t tab = line.find('\t');
      const std::string_view call = line.substr(0, tab);
      line = tab == std::string_view::npos ? std::string_view() : line.substr(tab + 1);
      if (call.starts_with('-')) {
        leave.insert(call.substr(1));
      } else {
        calls.insert(call);
      }
    }
  });
  if (leave.contains("")) return {};
  std::string list;
  for (std::string_view call : calls) {
    if (leave.contains(call)) continue;
    list += list.empty() ? "[" : ",[";
    bool first = true;
    while (true) {
      const size_t end = call.find(kArgument);
      if (!first) list += ',';
      first = false;
      AppendQuoted(list, call.substr(0, end));
      if (end == std::string_view::npos) break;
      call.remove_prefix(end + 1);
    }
    list += ']';
  }
  if (list.empty()) return {};
  // A page that follows may still get it, so it looks where it is.
  std::string out = "(()=>{if(location.hostname!==";
  AppendQuoted(out, host);
  out += ")return;const calls=[" + list + "];\n";
  out += kScriptletLibrary;
  out += "})()";
  return out;
}

}  // namespace sill
