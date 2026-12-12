// What the pages of Sill show and do.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/bookmarks.h"
#include "core/form_data.h"
#include "core/history.h"
#include "core/internal_pages.h"
#include "core/passwords.h"
#include "core/settings.h"
#include "core/spaces.h"
#include "core/suggestions.h"
#include "engine/downloads.h"
#include "engine/extensions.h"
#include "engine/permissions.h"
#include "platform/browser_import.h"
#include "ui/panel.h"
#include "ui/popover.h"

namespace sill {

enum class SpaceAction {
  kOpen,
  kRename,
  kDelete,
  kNew,
  kRenameProfile,
  kDeleteProfile,
  kNewProfile
};

class Pages {
 public:
  struct Callbacks {
    std::function<void(PanelPage page, bool fresh)> show;
    std::function<void(const std::wstring& url)> open;
    std::function<void(const std::wstring& url)> open_bookmark;
    std::function<void()> settings_changed;
    std::function<void()> bookmarks_changed;
    std::function<void()> history_changed;                     // other than by a visit
    std::function<bool()> clear_browsing_data;                 // false when the engine does not run
    std::function<std::vector<std::wstring>()> allowed_sites;  // where blocking is off
    std::function<void(const std::wstring& site)> block_again;
    std::function<void()> edit_filters;  // the user's own, in a program for text
    std::function<const std::vector<ExtensionInfo>&()> extensions;
    std::function<void(const ExtensionInfo& info)> open_extension;
    std::function<void(const ExtensionInfo& info)> remove_extension;
    std::function<void(const ExtensionInfo& info, bool on)> enable_extension;
    std::function<bool()> is_default_browser;
    std::function<void()> make_default_browser;
    std::function<bool()> is_installed;
    std::function<std::string()> ready_update;  // the version that comes next, or empty
    std::function<void()> install;
    std::function<const Passwords&()> passwords;
    std::function<void(const Login& login)> copy_password;
    std::function<void(const Login& login)> remove_password;
    std::function<const FormData&()> forms;
    std::function<void(bool card, uint32_t id)> edit_form;  // 0 for a new one
    std::function<void(uint32_t id)> remove_form;
    std::function<void()> import_passwords;
    std::function<void(size_t browser)> import_browser;  // of OtherBrowsers()
    std::function<SpaceId()> home_space;                 // of this window
    std::function<const Spaces&()> spaces;
    std::function<const wchar_t*(const Space& space)> space_glyph;
    std::function<void(SpaceAction action, uint32_t id)> space_action;
    std::function<void()> open_settings;
    std::function<void(const std::wstring& url)> edit_bookmark;
    std::function<std::vector<SitePermission>()> permissions;
    std::function<void()> refresh_permissions;
    std::function<void(const SitePermission& permission)> forget_permission;
    std::function<HWND()> window;
  };

  Pages(Settings& settings, Downloads& downloads) : settings_(settings), downloads_(downloads) {}

  // Whose history and bookmarks they are about. Without a history nothing is written down.
  void SetStore(std::wstring history_path, std::wstring bookmarks_path);

  void SetCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }

  // The page in front, or none.
  void Show(InternalPage page);
  void OnAction(size_t row, int action);
  void OnQuery(const std::wstring& query);
  void OnDownloadsChanged();
  // Another window changed them.
  void UseBookmarksOf(const Pages& other);
  void OnHistoryChanged(const Pages& other);
  void OnPermissionsChanged();
  void OnSpacesChanged() { OnPermissionsChanged(); }
  void OnExtensionsChanged() { OnPermissionsChanged(); }
  void OnPasswordsChanged() { OnPermissionsChanged(); }
  // What another browser kept. How many were new.
  size_t ImportBookmarks(const std::vector<ImportedBookmark>& bookmarks);
  void ImportHistory(std::vector<Visit> visits);
  void Say(std::wstring note);  // in the settings
  void OpenSpaces();            // the settings of them
  void OpenExtensions();

  // The card with the latest of a page, and what was clicked in it.
  PopoverPage MakePopover(InternalPage page);
  void OnPopover(bool side, size_t index);
  void MoveInPopover(size_t from, size_t to);   // in the card of a folder
  std::wstring PopoverUrl(size_t index) const;  // of an item, or nothing
  InternalPage popover_page() const { return popover_page_; }
  // The card of bookmarks shows that folder, or the latest of all for "".
  void SetPopoverFolder(std::wstring folder) { popover_folder_ = std::move(folder); }
  const std::wstring& popover_folder() const { return popover_folder_; }

  // A page was visited, whose history is in that file.
  void Record(const std::wstring& history_path, const std::wstring& url, const std::wstring& title);
  const Bookmarks& bookmarks() const { return bookmarks_; }
  void MoveBookmark(size_t from, size_t to);  // indexes into bookmarks().items()
  void RemoveBookmark(const std::wstring& url);
  void EditBookmark(const std::wstring& url, const std::wstring& address, const std::wstring& title,
                    const std::wstring& folder);
  void FileBookmark(const std::wstring& url, const std::wstring& folder);  // "" for out of it
  void MoveFolder(const std::wstring& from, const std::wstring& to);  // to the place of that one
  void RenameFolder(const std::wstring& from, const std::wstring& to);
  void RemoveFolder(const std::wstring& folder);  // its bookmarks stay
  // Keeps the page, or no longer when it is kept.
  void ToggleBookmark(const std::wstring& url, const std::wstring& title);
  // From the history and the bookmarks. What it needs is read at the first call and kept until
  // ForgetSuggestions.
  std::vector<Suggestion> Suggest(const std::wstring& text);
  void ForgetSuggestions() { suggestions_.reset(); }

  // Rewrites the file without what is too old. Once, at the start.
  void TidyHistoryFile(std::wstring path);

 private:
  struct Target {  // what a row is about
    int64_t time = 0;
    std::wstring url;
    uint32_t download = 0;
    int action = 0;  // of an item of a card, and of its button
    int side = 0;
  };

  void Refresh(bool fresh);
  void TidyOwnHistory();
  void LoadBookmarks();
  std::vector<PanelRow> HistoryRows();
  std::vector<PanelRow> BookmarkRows();
  std::vector<PanelRow> DownloadRows();
  struct Setting {
    int category = 0;
    PanelRow row;
    Target target;
  };
  std::vector<Setting> AllSettings() const;
  void ShowSettings(bool fresh);
  void OnHistoryAction(const Target& target, int action);
  void OnBookmarkAction(const Target& target, int action);
  void OnDownloadAction(const Target& target, int action);
  void OnSettingsAction(const Target& target, int action);
  // Nothing when the file could not be read: it must not be written back then.
  std::optional<std::vector<Visit>> ReadHistory() const;
  std::vector<Visit> RecentVisits() const;  // in the order of time
  void WriteHistory(const std::vector<Visit>& visits);
  bool SaveBookmarks(Bookmarks bookmarks);
  bool Confirm(int action);  // true the second time in a row

  std::shared_ptr<int> alive_ = std::make_shared<int>(0);  // what a late answer asks first
  Settings& settings_;
  Downloads& downloads_;
  std::wstring history_path_;
  std::wstring bookmarks_path_;
  Bookmarks bookmarks_;
  bool bookmarks_read_ = true;  // false when the file must not be written over
  Callbacks callbacks_;
  InternalPage page_ = InternalPage::kNone;
  std::wstring query_;
  std::wstring note_;
  bool all_regions_ = false;  // in the settings, regional lists of every language
  int category_ = 0;          // of the settings
  int asked_ = 0;             // the action that waits to be confirmed
  uint64_t asked_at_ = 0;
  std::optional<std::vector<Visit>> visits_;  // while the history page is in front
  std::optional<SuggestionSource> suggestions_;
  std::vector<std::wstring> other_browsers_;  // found when the settings were opened
  std::vector<Target> targets_;
  InternalPage popover_page_ = InternalPage::kNone;
  std::vector<Target> popover_targets_;
  std::wstring popover_folder_;
};

}  // namespace sill
