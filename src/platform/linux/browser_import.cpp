// Placeholder until the Linux implementation: fails closed.
#include "platform/browser_import.h"

namespace sill {

std::vector<OtherBrowser> OtherBrowsers() { return {}; }
std::vector<ImportedBookmark> BookmarksOf(const OtherBrowser&) { return {}; }
std::vector<Visit> HistoryOf(const OtherBrowser&, int) { return {}; }

}  // namespace sill
