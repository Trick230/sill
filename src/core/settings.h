// What the user chose. Kept as "name=value" lines, so a version that does not know one leaves it
// be.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct SearchEngine {
  const char* id;         // in the file
  const wchar_t* name;    // as shown
  const wchar_t* prefix;  // of the address, before the words
};

std::span<const SearchEngine> SearchEngines();

enum class ThemeChoice { kSystem, kLight, kDark };

struct Appearance {
  ThemeChoice theme = ThemeChoice::kSystem;
  bool card = false;      // room around the page, and round corners
  bool tabs_top = false;  // in a bar over the page, not in a column
  bool column_right = false;
  int column_width = 232;  // device-independent pixels
  int scale = 108;         // per cent
  bool glass = true;       // what is behind the window shows through
  bool motion = true;
  bool bookmarks = true;  // over the tabs

  bool operator==(const Appearance&) const = default;
};

struct Settings {
  static constexpr int kForever = -1;  // of history_days; 0 keeps none

  bool blocking = true;
  bool strict = true;          // the engine's own tracking prevention
  bool count_blocked = false;  // on each page; it loads about 15% slower
  std::string
      lists;  // ids of the filter lists in use, between commas; empty for those of the start
  int64_t budget_mb = 600;
  int64_t suspend_minutes = 1;
  int64_t discard_minutes = 5;
  std::string search = "google";
  bool restore_session = true;
  std::wstring download_dir;  // empty for the folder of Windows
  bool ask_where = false;
  bool save_passwords = true;  // offers to
  int history_days = 90;
  bool new_tab_last = true;  // or next to the active one
  bool link_last = false;
  bool close_to_last = false;
  Appearance look;

  // Lines of names this version does not know, to be written back.
  std::vector<std::string> unknown;

  const SearchEngine& Engine() const;

  bool operator==(const Settings&) const = default;
};

std::string EncodeSettings(const Settings& settings);

// Values out of range become the nearest one allowed; what cannot be read keeps its default.
Settings DecodeSettings(std::string_view data);

}  // namespace sill
