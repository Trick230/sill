// One window of Sill: its tabs, their pages, and what they ask and show.
#pragma once

#include <windows.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/install.h"
#include "app/options.h"
#include "app/pages.h"
#include "app/single_instance.h"
#include "app/updater.h"
#include "core/form_data.h"
#include "core/passwords.h"
#include "core/session_codec.h"
#include "core/settings.h"
#include "core/spaces.h"
#include "core/tab_model.h"
#include "engine/downloads.h"
#include "engine/engine.h"
#include "engine/tab_host.h"
#include "platform/consent.h"
#include "platform/ui_thread.h"
#include "ui/main_window.h"

namespace sill {

class Application;

class BrowserWindow final : public TabModelObserver {
 public:
  explicit BrowserWindow(Application& app);
  BrowserWindow(const BrowserWindow&) = delete;
  BrowserWindow& operator=(const BrowserWindow&) = delete;

  bool Create(HINSTANCE instance);
  // Shows it, with that space in front.
  void Start(SpaceId space, int show_command);
  void TidyFiles();  // once, as Sill starts

  HWND hwnd() const { return window_.hwnd(); }
  bool running() const { return running_; }
  bool HandleKey(UINT key, bool repeated) { return window_.HandleKey(key, repeated); }
  void SetDispatching(bool on) { window_.SetDispatching(on); }
  void OnInput(const std::wstring& text);
  void SaveSpaces();
  SpaceId home_space() const { return space_; }  // in front, or behind the private tabs
  bool HasSpace(SpaceId space) const { return model_.TabsOf(space) != nullptr; }
  bool HasTab(TabId id) const { return model_.Find(id) != nullptr; }
  // Another space comes in front. False when each is in front in some window.
  bool LeaveSpace();
  void OnSpacesChanged();
  void OnLowMemory();
  void OnUpdateReady() { pages_.OnExtensionsChanged(); }
  void OnExtensionsChanged();
  void OnDownloadsChanged();
  void OnDownloadStarted();
  bool ShowEngineDownloads(TabId id, Downloads::EngineList how);

  // TabModelObserver
  void OnTabsChanged() override;
  void OnActiveTabChanged(TabId, TabId) override {}
  void OnTabClosing(TabId) override {}

 private:
  Session ReadSession(SpaceId space) const;
  void SaveSession();
  InstallPlaces Places() const;
  void UsePasswords();  // those of the profile in front
  void UseForms();      // likewise
  bool SaveForms();
  // Windows asks for the PIN, face or finger of the user.
  void AskUser(const std::wstring& message, std::function<void(Consent)> done);
  void AskForm(bool card, uint32_t id);  // 0 for a new one
  bool SavePasswords();
  void OnLogin(TabId id, Login login);
  void AskLogin(TabId id, Login login);
  void ImportPasswords();
  void ImportBrowser(size_t index);
  void OnTabsShown();
  void AddExtension();
  void ShowExtensionError(const std::wstring& name, const std::wstring& error);
  void OpenExtension(const ExtensionInfo& info);
  bool OnExtensionKey(UINT key, bool repeated);
  void RunExtensionCommand(const ExtensionInfo& info, const std::string& name);
  void OpenSidePanel(const ExtensionInfo& info);
  PopoverPage ExtensionsCard();
  std::wstring SessionPath(SpaceId space) const;
  std::wstring StorePath(const wchar_t* name, const std::wstring& store) const;
  std::wstring StoreOfTab(TabId id) const;
  std::wstring HistoryPathOf(TabId id) const;
  const Space& ActiveSpace() const;  // the one behind the private tabs, when they are in front
  void Activate();
  void UseSettings();
  void TakeSpace(SpaceId space, BrowserWindow& from);  // its tabs, with their pages
  bool IsElsewhere(SpaceId space) const;               // in front in another window
  bool SaidElsewhere(SpaceId space);                   // likewise, and the user is told
  void ForOthers(const std::function<void(BrowserWindow&)>& tell);
  void UseStore();    // of the space in front
  void ShowSpaces();  // in the column
  void SwitchSpace(SpaceId space);
  void ShowTab(TabId id);
  std::vector<SpaceId> Strip() const;
  void TogglePrivate();
  void OnProfileMenu(POINT point);
  void OnSpaceMenu(size_t index, POINT point);
  void AskNewSpace(ProfileId profile);
  void AskNewProfile();
  void AskRename(SpaceId space);
  void AskRenameProfile(ProfileId profile);
  void AskDeleteSpace(SpaceId space);
  void AskDeleteProfile(ProfileId profile);
  void EraseStore(const std::wstring& store);
  void OnSpaceAction(SpaceAction action, uint32_t id);
  void OnCommand(Command command);
  // Asks first when a page has something that would be lost.
  void OnCloseAsked();
  void OnClosing();
  void OnPageShown();
  void OpenInternal(const wchar_t* url);
  void ShowPopover(InternalPage page);
  void OnPopover(Popover::Part part, size_t index);
  void OnPopoverMoved(size_t from, size_t to);
  void OpenBookmark(std::wstring url, bool background);
  void ShowFolder(const std::wstring& folder);  // its card
  // The card of what the site in front may do, and what a click on it does.
  void ShowSiteCard();
  PopoverPage MakeSiteCard();
  void OnSiteCard(Popover::Part part, size_t index);
  void AskEditBookmark(const std::wstring& url);
  // With a name, an address and a folder in the fields, and what was wrong with those before.
  void AskBookmark(const std::wstring& url, std::vector<std::wstring> fields, std::wstring note);
  void AskNewFolder(const std::wstring& url);  // for that bookmark
  void AskRenameFolder(const std::wstring& folder);
  void ApplySettings();
  void EditUserFilters();  // makes the file when there is none, and opens it
  TabHost::Config HostConfig();
  bool OnMessage(UINT message, WPARAM wparam, LRESULT* result);
  bool OnTimer(UINT_PTR timer);
  bool OnTestMessage(UINT message, WPARAM wparam, LRESULT* result);

  // Of the process, for every window.
  Application& app_;
  const Options& options_;
  const std::wstring& settings_path_;
  Settings& settings_;
  const std::wstring& spaces_path_;
  const std::wstring& next_path_;
  const std::wstring& erase_path_;
  Spaces& spaces_;
  std::map<SpaceId, std::string>& sessions_;
  SingleInstance& instance_;
  UiThread& ui_thread_;
  Downloads& downloads_;
  Engine& engine_;
  Updater& updater_;

  SpaceId space_ = kFirstSpace;
  bool has_private_ = false;
  FormData forms_;
  std::wstring forms_path_;
  bool forms_read_ = true;  // as of the passwords
  std::vector<FormEntry> offered_forms_;
  Passwords passwords_;
  std::wstring passwords_path_;
  bool passwords_read_ = true;  // false when the file must not be written over
  std::vector<Login> offered_;  // in the list that is open
  std::wstring strong_;         // the new password that is offered
  std::wstring copied_;         // that is on the clipboard
  std::map<TabId, uint32_t> login_turns_;
  std::optional<StoreItem> store_item_;  // that the page in front is about
  bool adding_ = false;
  std::string adding_id_;
  bool extensions_card_ = false;  // the card in front is that of the extensions
  bool site_card_ = false;        // or that of the site
  // What each row of the site's card does.
  struct SiteRow {
    enum class Does { kNothing, kBlocking, kSound, kFloat, kRead, kForget, kZoom, kClear } does{};
    SitePermission permission;
  };
  std::vector<SiteRow> site_rows_;
  std::wstring site_cleared_;  // the origin whose data was just cleared
  Pages pages_;
  TabModel model_;
  TabHost host_;
  MainWindow window_;
  TabId shown_tab_ = kNoTab;  // whose page of Sill is in front
  InternalPage shown_page_ = InternalPage::kNone;
  bool closing_ = false;  // pages are asked whether they have something to lose
  bool running_ = false;  // the session is restored and the window is not closing
  bool save_pending_ = false;
  bool maintaining_ = false;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);  // what a late answer asks first
};

// Of the filter lists that are chosen.
std::vector<std::wstring> ListAddresses(const Settings& settings);
// Of the user's own filters.
std::wstring UserFiltersPath(const Options& options);

}  // namespace sill
