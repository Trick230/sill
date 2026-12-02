// The script filters of the lists ("##+js"), for the kinds that Sill has an implementation of. What
// a list gives is only data: names, values and patterns. It is never run.
#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace sill {

class Scriptlets {
 public:
  // A trusted list may also use the kinds that can do anything in a page.
  void AddList(std::string_view text, bool trusted = false);

  // One line per host, sorted: the host, then a tab and a call for each filter. Read by ScriptFor.
  std::string Index() const;

  size_t skipped() const { return skipped_; }

 private:
  void AddFilter(std::string_view hosts, bool exception, std::string_view call, bool trusted);

  // For each host, calls, and with a leading '-' those to leave out.
  std::map<std::string, std::set<std::string>, std::less<>> sites_;
  std::set<std::string> everywhere_left_out_;
  size_t skipped_ = 0;
};

// The script for a page of this host, to run before its own. Empty when there is nothing to do.
std::string ScriptFor(std::string_view index, std::string_view host);

}  // namespace sill
