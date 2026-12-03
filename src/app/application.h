// Wires the model, the engine and the window together, and keeps the session saved.
#pragma once

#include <windows.h>

#include <map>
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

class Application : public TabModelObserver {
 public:
  explicit Application(Options options);
  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;

  int Run(HINSTANCE instance, int show_command);

  // TabModelObserver
  void OnTabsChanged() override;
  void OnActiveTabChanged(TabId, TabId) override {}
  void OnTabClosing(TabId) override {}

 private:
  Session ReadSession(SpaceId space) const;
  void RestoreSession();
  void SaveSession();
  void StartUpdater();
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
  std::wstring UserFiltersPath() const;
  std::wstring StorePath(const wchar_t* name, const std::wstring& store) const;
  std::wstring StoreOfTab(TabId id) const;
  std::wstring HistoryPathOf(TabId id) const;
  void LoadSpaces();
  void SaveSpaces();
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
  void OnInput(const std::wstring& text);
  // Asks first when a page has something that would be lost.
  void OnCloseAsked();
  void OnClosing();
  void OnPageShown();
  void OpenInternal(const wchar_t* url);
  void ShowPopover(InternalPage page);
  void OnPopover(Popover::Part part, size_t index);
  void OpenBookmark(std::wstring url, bool background);
  void ShowFolder(const std::wstring& folder);  // its card
  // The card of what the site in front may do, and what a click on it does.
  void ShowSiteCard();
  PopoverPage MakeSiteCard();
  void OnSiteCard(Popover::Part part, size_t index);
  void AskEditBookmark(const std::wstring& url);
  void AskRenameFolder(const std::wstring& folder);
  void ApplySettings();
  void EditUserFilters();  // makes the file when there is none, and opens it
  Engine::Config EngineConfig();
  TabHost::Config HostConfig();
  void OnLowMemory();
  bool OnMessage(UINT message, WPARAM wparam, LRESULT* result);
  bool OnTimer(UINT_PTR timer);
  bool OnTestMessage(UINT message, WPARAM wparam, LRESULT* result);

  Options options_;
  std::wstring settings_path_;
  Settings settings_;
  std::wstring spaces_path_;
  std::wstring next_path_;
  std::wstring erase_path_;
  Spaces spaces_;
  std::map<SpaceId, std::string> sessions_;  // of spaces that were opened, as they were saved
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
  SingleInstance instance_;
  UiThread ui_thread_;
  Downloads downloads_;
  Pages pages_;
  TabModel model_;
  Engine engine_;
  TabHost host_;
  MainWindow window_;
  Updater updater_;
  bool ending_ = false;       // with Windows, which does not wait
  TabId shown_tab_ = kNoTab;  // whose page of Sill is in front
  InternalPage shown_page_ = InternalPage::kNone;
  bool closing_ = false;  // pages are asked whether they have something to lose
  bool running_ = false;  // the session is restored and the window is not closing
  bool save_pending_ = false;
  bool maintaining_ = false;
};

}  // namespace sill
