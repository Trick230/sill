#include "core/session_codec.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "core/utf.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-session 1";
constexpr double kMaxScroll = 1e9;

// Fields are separated by tabs and records by newlines, so neither may appear inside one.
std::string Field(std::wstring_view text) {
  std::string out = ToUtf8(text);
  for (char& c : out) {
    if (static_cast<unsigned char>(c) < 0x20) c = ' ';
  }
  return out;
}

std::string_view TakeUntil(std::string_view& rest, char separator) {
  const size_t end = rest.find(separator);
  const std::string_view part = rest.substr(0, end);
  rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  return part;
}

long long StoredScroll(double y) {
  return std::isfinite(y) && y > 0 && y < kMaxScroll ? std::llround(y) : 0;
}

}  // namespace

std::string EncodeSession(const std::vector<Tab>& tabs, size_t active) {
  std::string out(kHeader);
  out += '\n';
  for (size_t i = 0; i < tabs.size(); ++i) {
    const Tab& tab = tabs[i];
    out += i == active ? '1' : '0';
    if (tab.pinned) out += 'p';
    if (tab.muted) out += 'm';
    if (tab.group > 0) out += static_cast<char>('a' + tab.group - 1);
    out += '\t';
    out += std::to_string(StoredScroll(tab.scroll_y));
    out += '\t';
    out += Field(tab.url);
    out += '\t';
    out += Field(tab.title);
    out += '\n';
  }
  return out;
}

std::optional<Session> DecodeSession(std::string_view data) {
  if (TakeUntil(data, '\n') != kHeader) return std::nullopt;
  Session session;
  while (!data.empty()) {
    std::string_view line = TakeUntil(data, '\n');
    if (line.empty()) continue;
    const std::string_view active = TakeUntil(line, '\t');
    const std::string_view scroll = TakeUntil(line, '\t');
    long long y = 0;
    const char* const scroll_end = scroll.data() + scroll.size();
    const auto [end, error] = std::from_chars(scroll.data(), scroll_end, y);
    if (error != std::errc() || end != scroll_end) return std::nullopt;
    Tab tab;
    tab.scroll_y = static_cast<double>(y);
    tab.url = FromUtf8(TakeUntil(line, '\t'));
    tab.title = FromUtf8(line);
    for (const char mark : active.substr(std::min<size_t>(active.size(), 1))) {
      tab.pinned |= mark == 'p';
      tab.muted |= mark == 'm';
      if (mark >= 'a' && mark < 'a' + TabModel::kGroups - 1) tab.group = mark - 'a' + 1;
    }
    if (active.starts_with('1')) session.active = session.tabs.size();
    session.tabs.push_back(std::move(tab));
  }
  return session;
}

}  // namespace sill
