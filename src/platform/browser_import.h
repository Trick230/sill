// What other browsers on this PC keep, read from their files. Nothing of theirs is changed.
#pragma once

#include <string>
#include <vector>

#include "core/history.h"

namespace sill {

struct OtherBrowser {
  std::wstring name;
  std::wstring folder;  // of its first profile
};

std::vector<OtherBrowser> OtherBrowsers();

// Of those that are made on Chromium. Without folders.
std::vector<Visit> BookmarksOf(const OtherBrowser& browser);
// The last visits, the oldest first.
std::vector<Visit> HistoryOf(const OtherBrowser& browser, int days);

}  // namespace sill
