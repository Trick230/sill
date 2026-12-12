#include "core/firefox_profile.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

std::string_view Trim(std::string_view text) {
  constexpr std::string_view kSpace = " \t\r\n";
  const size_t first = text.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpace) + 1 - first);
}

bool StartsWith(std::string_view text, std::string_view prefix) {
  return text.substr(0, prefix.size()) == prefix;
}

bool LooksAbsolute(std::string_view path) {
  if (path.empty()) return false;
  if (path[0] == '/' || path[0] == '\\') return true;
  return path.size() >= 2 && path[1] == ':' &&
         ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'));
}

bool HasDotDot(std::string_view path) {
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find_first_of("/\\", start);
    if (end == std::string_view::npos) end = path.size();
    if (path.substr(start, end - start) == "..") return true;
    start = end + 1;
  }
  return false;
}

struct Section {
  std::string path;
  bool has_relative = false;
  bool relative = true;
  bool is_default = false;
  bool install = false;
  std::string install_default;  // the Default= of an [Install*]: a path
};

}  // namespace

std::vector<FirefoxProfile> FirefoxProfiles(std::string_view ini) {
  if (StartsWith(ini, "\xEF\xBB\xBF")) ini.remove_prefix(3);
  std::vector<Section> profiles;
  std::vector<Section> installs;
  Section* current = nullptr;
  while (!ini.empty()) {
    const size_t end = ini.find('\n');
    const std::string_view line = Trim(ini.substr(0, end));
    ini = end == std::string_view::npos ? std::string_view() : ini.substr(end + 1);
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      const std::string_view name =
          line.substr(1, close == std::string_view::npos ? std::string_view::npos : close - 1);
      if (StartsWith(name, "Install")) {
        current = &installs.emplace_back();
        current->install = true;
      } else if (StartsWith(name, "Profile")) {
        current = &profiles.emplace_back();
      } else {
        current = nullptr;
      }
      continue;
    }
    const size_t equals = line.find('=');
    if (!current || equals == std::string_view::npos) continue;
    const std::string_view key = Trim(line.substr(0, equals));
    const std::string value(Trim(line.substr(equals + 1)));
    if (key == "Path") {
      current->path = value;
    } else if (key == "IsRelative") {
      current->has_relative = true;
      current->relative = value != "0";
    } else if (key == "Default") {
      if (current->install) {
        current->install_default = value;
      } else {
        current->is_default = value == "1";
      }
    }
  }

  std::vector<FirefoxProfile> out;
  const auto add = [&out](std::string path, bool relative) {
    if (path.empty()) return;
    if (LooksAbsolute(path)) {
      relative = false;
    } else if (!relative || HasDotDot(path)) {
      return;  // never looked for in the working folder, nor outside the one of Firefox
    }
    const auto same = [&](const FirefoxProfile& other) {
      return other.path == path && other.is_relative == relative;
    };
    if (std::ranges::none_of(out, same)) out.push_back({std::move(path), relative});
  };
  for (const Section& install : installs) {
    if (install.install_default.empty()) continue;
    bool relative = true;
    for (const Section& profile : profiles) {
      if (profile.path == install.install_default) {
        relative = profile.relative;
        break;
      }
    }
    add(install.install_default, relative);
  }
  for (const Section& profile : profiles) {
    if (profile.is_default) add(profile.path, profile.relative);
  }
  for (const Section& profile : profiles) add(profile.path, profile.relative);
  return out;
}

}  // namespace sill
