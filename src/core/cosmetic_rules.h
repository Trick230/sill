// Turns the element hiding filters of Adblock Plus lists into style sheets.
#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/procedural.h"

namespace sill {

// Plain CSS selectors for every site; those that need a script only for the sites they name.
class CosmeticRules {
 public:
  void AddList(std::string_view text);

  // One sheet for every page: the filters that name no site and that no site makes an exception of.
  std::string GenericCss() const;

  // The filters of each site, one line per host, sorted. Read by SiteCss.
  std::string SiteIndex() const;

  // Hosts where the generic sheet does not apply, one per line.
  std::string GenericExceptions() const;

  size_t skipped() const { return skipped_; }

 private:
  void AddFilter(std::string_view line, size_t marker);

  std::set<std::string, std::less<>> generic_;
  std::set<std::string, std::less<>> generic_exceptions_;  // selectors
  std::set<std::string, std::less<>> exception_hosts_;
  // For each host, selectors to hide, and with a leading '-' those to leave alone.
  std::map<std::string, std::set<std::string>, std::less<>> sites_;
  size_t skipped_ = 0;
};

// The rest of the line of a host in an index of sorted lines, or empty.
std::string_view FindHost(std::string_view index, std::string_view host);

// The sheet for a host: its filters and those of its parent domains. Empty when there are none.
std::string SiteCss(std::string_view index, std::string_view host);

// The filters for a host that need the script of ProceduralScript.
std::vector<Procedure> SiteProcedures(std::string_view index, std::string_view host);

// A script that adds the sheet to the page.
std::string StyleScript(std::string_view css);

}  // namespace sill
