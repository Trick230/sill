// Pages that Sill draws itself. They are tabs like any other, but no engine is behind them.
#pragma once

#include <string_view>

namespace sill {

// Extensions have a card only; the rest is in the settings.
enum class InternalPage { kNone, kHistory, kDownloads, kSettings, kBookmarks, kExtensions };

inline constexpr wchar_t kHistoryUrl[] = L"sill:history";
inline constexpr wchar_t kDownloadsUrl[] = L"sill:downloads";
inline constexpr wchar_t kSettingsUrl[] = L"sill:settings";
inline constexpr wchar_t kBookmarksUrl[] = L"sill:bookmarks";

constexpr InternalPage InternalPageOf(std::wstring_view url) {
  if (url == kHistoryUrl) return InternalPage::kHistory;
  if (url == kDownloadsUrl) return InternalPage::kDownloads;
  if (url == kSettingsUrl) return InternalPage::kSettings;
  if (url == kBookmarksUrl) return InternalPage::kBookmarks;
  return InternalPage::kNone;
}

// Any address that only Sill may go to.
constexpr bool IsInternalUrl(std::wstring_view url) { return url.starts_with(L"sill:"); }

constexpr const wchar_t* TitleOf(InternalPage page) {
  switch (page) {
    case InternalPage::kHistory:
      return L"History";
    case InternalPage::kDownloads:
      return L"Downloads";
    case InternalPage::kSettings:
      return L"Settings";
    case InternalPage::kBookmarks:
      return L"Bookmarks";
    default:
      return L"";
  }
}

}  // namespace sill
