#include "core/settings.h"

#include <algorithm>

#include "core/records.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-settings 1";

constexpr SearchEngine kEngines[] = {
    {"google", L"Google", L"https://www.google.com/search?q="},
    {"duckduckgo", L"DuckDuckGo", L"https://duckduckgo.com/?q="},
    {"bing", L"Bing", L"https://www.bing.com/search?q="},
    {"brave", L"Brave Search", L"https://search.brave.com/search?q="},
    {"startpage", L"Startpage", L"https://www.startpage.com/sp/search?query="},
    {"ecosia", L"Ecosia", L"https://www.ecosia.org/search?q="},
};

struct Range {
  int64_t low;
  int64_t high;
};
constexpr Range kBudget{300, 8'192};
constexpr Range kSuspend{1, 60};
constexpr Range kDiscard{1, 1'440};
constexpr Range kColumn{180, 320};
constexpr Range kScale{90, 140};
constexpr const char* kThemes[] = {"system", "light", "dark"};
constexpr Range kHistory{Settings::kForever, 3'650};

void ReadNumber(std::string_view text, Range range, auto& value) {
  if (const auto number = ToNumber(text)) {
    value = static_cast<std::remove_reference_t<decltype(value)>>(
        std::clamp(*number, range.low, range.high));
  }
}

void ReadSwitch(std::string_view text, bool& value) {
  if (text == "0" || text == "1") value = text == "1";
}

void Put(std::string& out, std::string_view name, std::string_view value) {
  ((out += name) += '=') += value;
  out += '\n';
}

}  // namespace

std::span<const SearchEngine> SearchEngines() { return kEngines; }

const SearchEngine& Settings::Engine() const {
  const auto it = std::ranges::find_if(
      kEngines, [this](const SearchEngine& engine) { return engine.id == search; });
  return it == std::end(kEngines) ? kEngines[0] : *it;
}

std::string EncodeSettings(const Settings& settings) {
  std::string out(kHeader);
  out += '\n';
  Put(out, "blocking", settings.blocking ? "1" : "0");
  Put(out, "strict", settings.strict ? "1" : "0");
  Put(out, "count_blocked", settings.count_blocked ? "1" : "0");
  if (!settings.lists.empty()) Put(out, "lists", settings.lists);
  Put(out, "budget_mb", std::to_string(settings.budget_mb));
  Put(out, "suspend_minutes", std::to_string(settings.suspend_minutes));
  Put(out, "discard_minutes", std::to_string(settings.discard_minutes));
  Put(out, "search", settings.Engine().id);
  Put(out, "restore_session", settings.restore_session ? "1" : "0");
  Put(out, "download_dir", ToField(settings.download_dir));
  Put(out, "ask_where", settings.ask_where ? "1" : "0");
  Put(out, "history_days", std::to_string(settings.history_days));
  const Appearance& look = settings.look;
  Put(out, "theme", kThemes[static_cast<size_t>(look.theme)]);
  Put(out, "card", look.card ? "1" : "0");
  Put(out, "column_right", look.column_right ? "1" : "0");
  Put(out, "column_width", std::to_string(look.column_width));
  Put(out, "scale", std::to_string(look.scale));
  Put(out, "tabs_top", look.tabs_top ? "1" : "0");
  Put(out, "glass", look.glass ? "1" : "0");
  Put(out, "motion", look.motion ? "1" : "0");
  Put(out, "bookmarks_over_tabs", look.bookmarks ? "1" : "0");
  Put(out, "new_tab_last", settings.new_tab_last ? "1" : "0");
  Put(out, "save_passwords", settings.save_passwords ? "1" : "0");
  Put(out, "link_last", settings.link_last ? "1" : "0");
  Put(out, "close_to_last", settings.close_to_last ? "1" : "0");
  for (const std::string& line : settings.unknown) (out += line) += '\n';
  return out;
}

Settings DecodeSettings(std::string_view data) {
  Settings settings;
  const auto take_line = [&data] {
    std::string_view line = TakeField(data, '\n');
    if (line.ends_with('\r')) line.remove_suffix(1);
    return line;
  };
  if (take_line() != kHeader) return settings;
  while (!data.empty()) {
    const std::string_view line = take_line();
    std::string_view value = line;
    const std::string_view name = TakeField(value, '=');
    if (name == "blocking") {
      ReadSwitch(value, settings.blocking);
    } else if (name == "strict") {
      ReadSwitch(value, settings.strict);
    } else if (name == "count_blocked") {
      ReadSwitch(value, settings.count_blocked);
    } else if (name == "lists") {
      if (std::ranges::all_of(value, [](char c) { return c > ' ' && c < 0x7F; }))
        settings.lists = value;
    } else if (name == "budget_mb") {
      ReadNumber(value, kBudget, settings.budget_mb);
    } else if (name == "suspend_minutes") {
      ReadNumber(value, kSuspend, settings.suspend_minutes);
    } else if (name == "discard_minutes") {
      ReadNumber(value, kDiscard, settings.discard_minutes);
    } else if (name == "search") {
      settings.search = value;
      settings.search = settings.Engine().id;
    } else if (name == "restore_session") {
      ReadSwitch(value, settings.restore_session);
    } else if (name == "download_dir") {
      settings.download_dir = FromUtf8(value);
    } else if (name == "ask_where") {
      ReadSwitch(value, settings.ask_where);
    } else if (name == "history_days") {
      ReadNumber(value, kHistory, settings.history_days);
    } else if (name == "theme") {
      const auto it = std::ranges::find(kThemes, value);
      if (it != std::end(kThemes)) {
        settings.look.theme = static_cast<ThemeChoice>(it - std::begin(kThemes));
      }
    } else if (name == "card") {
      ReadSwitch(value, settings.look.card);
    } else if (name == "column_right") {
      ReadSwitch(value, settings.look.column_right);
    } else if (name == "column_width") {
      ReadNumber(value, kColumn, settings.look.column_width);
    } else if (name == "scale") {
      ReadNumber(value, kScale, settings.look.scale);
    } else if (name == "tabs_top") {
      ReadSwitch(value, settings.look.tabs_top);
    } else if (name == "glass") {
      ReadSwitch(value, settings.look.glass);
    } else if (name == "motion") {
      ReadSwitch(value, settings.look.motion);
    } else if (name == "bookmarks_over_tabs") {
      ReadSwitch(value, settings.look.bookmarks);
    } else if (name == "new_tab_last") {
      ReadSwitch(value, settings.new_tab_last);
    } else if (name == "save_passwords") {
      ReadSwitch(value, settings.save_passwords);
    } else if (name == "link_last") {
      ReadSwitch(value, settings.link_last);
    } else if (name == "close_to_last") {
      ReadSwitch(value, settings.close_to_last);
    } else if (!line.empty()) {
      settings.unknown.emplace_back(line);
    }
  }
  return settings;
}

}  // namespace sill
