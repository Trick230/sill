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

struct ImportedBookmark {
  Visit page;
  std::wstring folder;  // the one it is in, "" for none; folders in folders become one each
};

// Of those that are made on Chromium.
std::vector<ImportedBookmark> BookmarksOf(const OtherBrowser& browser);
// The last visits, the oldest first.
std::vector<Visit> HistoryOf(const OtherBrowser& browser, int days);

}  // namespace sill
