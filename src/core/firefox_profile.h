// Which profile of Firefox to read, from the text of its profiles.ini.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct FirefoxProfile {
  std::string path;         // UTF-8, '/' or '\' as written
  bool is_relative = true;  // to the folder of profiles.ini; an absolute-looking path never is
};

// The candidates, best first: the Default= of each [Install*] section, then the [Profile*] marked
// Default=1, then the others in file order. No duplicates. A relative path with a ".." component is
// dropped. An install path with no [Profile*] of the same Path is relative unless it is absolute.
std::vector<FirefoxProfile> FirefoxProfiles(std::string_view ini);

}  // namespace sill
