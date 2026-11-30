#include "core/url_skip.h"

#include <algorithm>
#include <cctype>

#include "core/cosmetic_rules.h"
#include "core/filter_rules.h"

namespace sill {
namespace {

std::string_view TakeUntil(std::string_view& rest, char separator) {
  const size_t end = rest.find(separator);
  const std::string_view part = rest.substr(0, end);
  rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  return part;
}

bool IsSeparator(char c) {
  return !std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.' &&
         c != '%';
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string Decode(std::string_view text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && HexValue(text[i + 1]) >= 0 &&
        HexValue(text[i + 2]) >= 0) {
      out += static_cast<char>(HexValue(text[i + 1]) * 16 + HexValue(text[i + 2]));
      i += 2;
    } else {
      out += text[i] == '+' ? ' ' : text[i];
    }
  }
  return out;
}

std::string Parameter(std::string_view url, std::string_view name) {
  const size_t question = url.find('?');
  if (question == std::string_view::npos) return {};
  std::string_view query = url.substr(question + 1);
  query = query.substr(0, query.find('#'));
  while (!query.empty()) {
    std::string_view value = TakeUntil(query, '&');
    if (TakeUntil(value, '=') == name) return Decode(value);
  }
  return {};
}

std::string_view HostPart(std::string_view url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string_view::npos) return {};
  const std::string_view rest = url.substr(scheme + 3);
  const std::string_view authority = rest.substr(0, rest.find_first_of("/?#"));
  if (authority.find('@') != std::string_view::npos) return {};  // a name in front of the host
  return authority.substr(0, authority.find(':'));
}

}  // namespace

bool MatchesPattern(std::string_view pattern, std::string_view text) {
  // Greedy with one place to come back to, so the time stays in proportion to both lengths.
  size_t p = 0, t = 0, star = std::string_view::npos, retry = 0;
  while (p < pattern.size()) {
    if (pattern[p] == '*') {
      star = p++;
      retry = t;
    } else if (t < text.size() &&
               (pattern[p] == '^' ? IsSeparator(text[t]) : pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (pattern[p] == '^' && t == text.size() && p + 1 == pattern.size()) {
      return true;
    } else if (star != std::string_view::npos && retry < text.size()) {
      p = star + 1;
      t = ++retry;
    } else {
      return false;
    }
  }
  return true;
}

std::string SkipTo(std::string_view index, std::string_view url) {
  if (!url.starts_with("http://") && !url.starts_with("https://")) return {};
  const std::string_view host = HostPart(url);
  if (host.empty()) return {};
  const std::string_view rest = url.substr(url.find("://") + 3 + host.size());
  std::string_view name = host;
  while (!name.empty()) {
    std::string_view line = FindHost(index, name);
    while (!line.empty()) {
      const std::string_view pattern = TakeUntil(line, '\t');
      const std::string_view parameter = TakeUntil(line, '\t');
      const bool add_https = TakeUntil(line, '\t') == "1";
      if (!MatchesPattern(pattern, rest)) continue;
      std::string target = Parameter(url, parameter);
      const bool has_scheme = target.starts_with("http://") || target.starts_with("https://");
      if (add_https) {
        if (target.starts_with("http://")) target.erase(0, 7);
        if (!target.starts_with("https://")) target = "https://" + target;
      }
      const bool clean = std::ranges::all_of(target, [](char c) {
        return c > ' ' && c < 0x7F && c != '"' && c != '\\' && c != '<' && c != '>';
      });
      const std::string_view to = HostPart(target);
      // Not an address inside the local network, which a number may be.
      const bool named = IsRuleHost(to) && to.find('.') != std::string_view::npos &&
                         std::isalpha(static_cast<unsigned char>(to.back())) != 0;
      if (clean && named && (has_scheme || add_https) && to != host) {
        return target;
      }
    }
    const size_t dot = name.find('.');
    if (dot == std::string_view::npos) break;
    name.remove_prefix(dot + 1);
  }
  return {};
}

}  // namespace sill
