#include "app/browser_window.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

#include "app/application.h"
#include "app/install.h"
#include "core/filter_lists.h"
#include "core/passwords.h"
#include "core/path.h"
#include "core/session_codec.h"
#include "core/url_input.h"
#include "core/utf.h"
#include "platform/browser_import.h"
#include "platform/consent.h"
#include "platform/crypto.h"
#include "platform/file.h"
#include "platform/shell.h"
#include "ui/frame_clock.h"

namespace sill {
namespace {

enum Timer : UINT_PTR { kSaveTimer = 1, kMaintainTimer };
constexpr UINT kSaveDelayMs = 1'500;
constexpr UINT kMaintainPeriodMs = 15'000;
constexpr ULONG kTimerToleranceMs = 1'000;  // lets Windows batch wake-ups

// End-to-end tests only, see --test-hooks.
constexpr UINT kTestQuery = WM_APP + 100;
constexpr UINT kTestLowMemory = WM_APP + 101;
enum TestQuery : WPARAM {
  kTabs,
  kLive,
  kSuspended,
  kActiveIndex,
  kCommitMb,
  kFieldVisible,
  kStatus,
  kRulesInstalled,
  kPopoverVisible,
  kFound,
  kTools,
  kMenu,
  kDialog,
  kLink,
  kZoomSign,
  kNotices,
  kValues,
  kSpace,
  kExtension,
  kPageButton,
  kFrames,
  kToolsStage,
  kBlocked,
  kSidePanel,          // whether one is shown
  kToggleSidePanel,    // of the site in front, as no extension can be added in the tests
  kAddLocalExtension,  // the one that the tests put in its folder and list
  kClickExtension,     // the first one
  kRunShortcut,        // the first one of it that is not its button
};

// Not one of those that are kept.
constexpr SpaceId kPrivateSpace = 0xFFFFFFFF;
constexpr wchar_t kGlyphPrivate[] = L"\uE727";

struct SpaceIcon {
  const wchar_t* glyph;
  const wchar_t* name;
};
constexpr SpaceIcon kSpaceIcons[Spaces::kIcons] = {
    {L"\uE80F", L"Home"},    {L"\uE821", L"Work"},     {L"\uE7BE", L"School"},
    {L"\uE7FC", L"Games"},   {L"\uE719", L"Shopping"}, {L"\uE8D6", L"Music"},
    {L"\uE714", L"Video"},   {L"\uE774", L"Web"},      {L"\uE716", L"People"},
    {L"\uE8F1", L"Reading"}, {L"\uE943", L"Code"},     {L"\uE734", L"Star"}};
constexpr const wchar_t* kSpaceColours[Spaces::kColours] = {L"None",  L"Blue", L"Green",
                                                            L"Amber", L"Red",  L"Purple"};
constexpr float kWash = 0.09f;
constexpr UINT kEraseMs = 8'000;
constexpr UINT kLoginMs = 1'500;
constexpr UINT kSecretMs = 30'000;  // that a password stays on the clipboard

MenuItem Item(int id, std::wstring text, bool checked = false, bool enabled = true) {
  MenuItem item;
  item.id = id;
  item.text = std::move(text);
  item.checked = checked;
  item.enabled = enabled;
  return item;
}

Question NameQuestion(std::wstring title, std::wstring text, std::wstring name) {
  Question question;
  question.title = std::move(title);
  question.text = std::move(text);
  question.fields.push_back({.label = L"Name", .text = std::move(name)});
  question.buttons = {L"OK", L"Cancel"};
  return question;
}

std::vector<std::wstring> LinesOf(const std::wstring& path) {
  std::vector<std::wstring> lines;
  const std::wstring text = FromUtf8(ReadWholeFile(path).value_or(""));
  for (size_t from = 0; from < text.size();) {
    const size_t end = std::min(text.find(L'\n', from), text.size());
    if (end > from) lines.push_back(text.substr(from, end - from));
    from = end + 1;
  }
  return lines;
}

void WriteLines(const std::wstring& path, const std::vector<std::wstring>& lines) {
  std::wstring text;
  for (const std::wstring& line : lines) text += line + L'\n';
  WriteFileAtomic(path, ToUtf8(text));
}

bool IsYes(const std::optional<Answer>& answer) { return answer && answer->button == 0; }

uint64_t Now() { return GetTickCount64(); }

DiscardLimits LimitsFrom(const Options& options, const Settings& settings) {
  DiscardLimits limits;
  limits.budget_mb = static_cast<uint64_t>(settings.budget_mb);
  limits.suspend_after_ms = static_cast<uint64_t>(settings.suspend_minutes) * 60'000;
  limits.discard_after_ms = static_cast<uint64_t>(settings.discard_minutes) * 60'000;
  if (options.budget_mb) limits.budget_mb = *options.budget_mb;
  if (options.suspend_after_ms) {
    limits.suspend_after_ms = std::max<uint64_t>(*options.suspend_after_ms, 1'000);
  }
  return limits;
}

std::optional<Session> LoadSession(const std::wstring& path) {
  const auto data = ReadWholeFile(path);
  return data ? DecodeSession(*data) : std::nullopt;
}

}  // namespace

std::vector<std::wstring> ListAddresses(const Settings& settings) {
  std::vector<std::wstring> out;
  for (const FilterList* list : ChosenLists(settings.lists, UserLanguage())) {
    out.emplace_back(list->url);
  }
  return out;
}

BrowserWindow::BrowserWindow(Application& app)
    : app_(app),
      options_(app.shared().options),
      settings_path_(app.shared().settings_path),
      settings_(app.shared().settings),
      spaces_path_(app.shared().spaces_path),
      next_path_(app.shared().next_path),
      erase_path_(app.shared().erase_path),
      spaces_(app.shared().spaces),
      sessions_(app.shared().sessions),
      instance_(app.shared().instance),
      ui_thread_(app.shared().ui_thread),
      downloads_(app.shared().downloads),
      engine_(app.shared().engine),
      updater_(app.shared().updater),
      pages_(settings_, downloads_),
      model_(Now, &app.shared().next_tab),
      host_(model_, ui_thread_, engine_, HostConfig()),
      window_(model_, host_, JoinPath(options_.data_dir, L"Icons")) {}

const Space& BrowserWindow::ActiveSpace() const {
  const Space* space = spaces_.FindSpace(space_);
  return space ? *space : spaces_.active();
}

void BrowserWindow::Start(SpaceId space, int show_command) {
  space_ = space;
  UseStore();
  ShowSpaces();
  OnDownloadsChanged();
  // The host reacts first, so the window draws what the engine is already doing.
  model_.AddObserver(&host_);
  model_.AddObserver(&window_);
  model_.AddObserver(this);
  window_.Show(show_command);
  if (BrowserWindow* from = app_.WindowOf(space)) {
    TakeSpace(space, *from);
    model_.Enter(space);
  } else {
    Session session = ReadSession(space);
    sessions_[space];
    model_.Restore(std::move(session.tabs), session.active, space);
  }
  running_ = true;
  OnTabsChanged();  // pages that came along are looked after
  if (show_command != SW_SHOWNOACTIVATE) spaces_.SetActive(space);
  for (BrowserWindow* window : app_.Open()) window->OnSpacesChanged();
}

void BrowserWindow::TidyFiles() {
  std::set<std::wstring> stores;
  for (const Space& space : spaces_.spaces()) stores.insert(spaces_.StoreOf(space));
  for (const std::wstring& store : stores) pages_.TidyHistoryFile(StorePath(L"history", store));
  // What was deleted while the engine could not.
  if (!LinesOf(erase_path_).empty()) {
    ui_thread_.PostDelayed(kEraseMs, [this] {
      if (!running_) return;
      for (const std::wstring& store : LinesOf(erase_path_)) EraseStore(store);
    });
  }
}

void BrowserWindow::Activate() {
  if (IsIconic(window_.hwnd())) ShowWindow(window_.hwnd(), SW_RESTORE);
  SetForegroundWindow(window_.hwnd());
  app_.OnWindowActivated(this);
}

bool BrowserWindow::IsElsewhere(SpaceId space) const {
  return std::ranges::any_of(app_.Open(), [this, space](const BrowserWindow* other) {
    return other != this && other->space_ == space;
  });
}

bool BrowserWindow::SaidElsewhere(SpaceId space) {
  if (!IsElsewhere(space)) return false;
  Question question;
  question.title = L"It is open in another window";
  question.text = L"Close that window first, or show another space there.";
  question.buttons = {L"OK"};
  window_.Ask(std::move(question), [](const std::optional<Answer>&) {});
  return true;
}

bool BrowserWindow::LeaveSpace() {
  for (const Space& other : spaces_.SpacesOf(ActiveSpace().profile)) {
    if (other.id == space_ || IsElsewhere(other.id)) continue;
    SwitchSpace(other.id);
    return true;
  }
  return false;
}

void BrowserWindow::TakeSpace(SpaceId space, BrowserWindow& from) {
  from.SaveSession();
  // The pages first: a tab that nobody has is not looked for.
  std::vector<std::pair<TabId, TabHost::Moved>> pages;
  if (const std::vector<Tab>* tabs = from.model_.TabsOf(space)) {
    for (const Tab& tab : *tabs) {
      if (auto page = from.host_.Take(tab.id)) pages.emplace_back(tab.id, std::move(*page));
    }
  }
  model_.PutSpace(space, from.model_.TakeSpace(space));
  for (auto& [id, page] : pages) host_.Put(id, std::move(page));
}

void BrowserWindow::ForOthers(const std::function<void(BrowserWindow&)>& tell) {
  for (BrowserWindow* other : app_.Open()) {
    if (other != this) tell(*other);
  }
}

void BrowserWindow::OnSpacesChanged() {
  ShowSpaces();
  pages_.OnSpacesChanged();
}

void BrowserWindow::UseSettings() {
  host_.SetLimits(LimitsFrom(options_, settings_));
  host_.SetCountBlocked(settings_.count_blocked);
  host_.SetColorScheme(settings_.look.theme);
  host_.SetLinkLast(settings_.link_last);
  model_.SetCloseToLast(settings_.close_to_last);
  window_.SetAppearance(settings_.look);
}

void BrowserWindow::OnExtensionsChanged() {
  if (!running_) return;
  pages_.OnExtensionsChanged();
  OnTabsShown();
}

void BrowserWindow::OnDownloadsChanged() {
  window_.SetDownloading(downloads_.list().ActiveProgress());
  pages_.OnDownloadsChanged();
  if (window_.popover_visible() && !extensions_card_ && !site_card_ &&
      pages_.popover_page() == InternalPage::kDownloads) {
    window_.UpdatePopover(pages_.MakePopover(InternalPage::kDownloads));
  }
}

void BrowserWindow::OnDownloadStarted() {
  if (!running_ || shown_page_ == InternalPage::kDownloads) return;
  if (window_.popover_visible()) return;
  extensions_card_ = site_card_ = false;
  window_.ShowPopover(InternalPage::kDownloads, pages_.MakePopover(InternalPage::kDownloads), true);
}

bool BrowserWindow::ShowEngineDownloads(TabId id, Downloads::EngineList how) {
  if (how == Downloads::EngineList::kShow) ShowTab(id);
  if (how != Downloads::EngineList::kHide) {
    if (model_.active_id() != id || IsIconic(window_.hwnd())) return false;
    window_.HidePopover();
  }
  return host_.ShowEngineDownloads(id, how != Downloads::EngineList::kHide);
}

TabHost::Config BrowserWindow::HostConfig() {
  TabHost::Config config;
  config.limits = LimitsFrom(options_, settings_);
  config.clock = Now;
  config.on_visit = [this](TabId id, const std::wstring& url, const std::wstring& title) {
    pages_.Record(HistoryPathOf(id), url, title);
  };
  config.store_of = [this](TabId id) { return StoreOfTab(id); };
  config.on_login = [this](TabId id, Login login) { OnLogin(id, std::move(login)); };
  config.knows_logins = [this](const std::wstring& origin) {
    return !passwords_.Of(origin).empty();
  };
  config.on_download = [this](TabId id, DownloadStart& start, bool is_private) {
    downloads_.OnStarting(id, start, is_private);
  };
  config.on_engine_gone = [this] {
    ui_thread_.Post([this] {
      if (running_) window_.HideExtensionViews();
    });
  };
  return config;
}

bool BrowserWindow::Create(HINSTANCE instance) {
  MainWindow::Callbacks callbacks;
  callbacks.on_command = [this](Command command) { OnCommand(command); };
  callbacks.on_input = [this](const std::wstring& text) { OnInput(text); };
  callbacks.on_remote_url = [this](std::wstring remote) {
    SwitchSpace(space_);  // not among the private ones
    model_.Add(std::move(remote), true);
  };
  callbacks.on_closing = [this] { OnCloseAsked(); };
  // Back from another program, where the user may have changed their own filters.
  callbacks.on_activated = [this] {
    host_.CheckUserFilters();
    if (running_) app_.OnWindowActivated(this);
  };
  callbacks.on_ending = [this] {
    app_.shared().ending = true;
    OnClosing();
  };
  callbacks.logins = [this](const std::wstring& origin, bool fresh) {
    std::vector<std::wstring> names;
    offered_ = passwords_.Of(origin);
    for (const Login& login : offered_) {
      names.push_back(login.user.empty() ? L"Password without a name" : login.user);
    }
    strong_.clear();
    if (fresh && settings_.save_passwords && passwords_read_ && !passwords_.IsNever(origin)) {
      constexpr size_t kBytes = 36;  // 18 letters
      strong_ = StrongPassword(RandomBytes(kBytes));
      if (!strong_.empty()) names.push_back(L"Use a strong password");
    }
    return names;
  };
  callbacks.on_login_chosen = [this](size_t index) {
    if (index < offered_.size()) {
      host_.FillLogin(offered_[index].user, offered_[index].password);
    } else if (!strong_.empty()) {
      host_.FillLogin({}, strong_);
    }
    offered_.clear();
    strong_.clear();
  };
  callbacks.forms = [this](bool card) {
    std::vector<std::wstring> names;
    offered_forms_ = forms_.Of(card);
    for (const FormEntry& entry : offered_forms_) names.push_back(entry.Label());
    return names;
  };
  callbacks.on_form_chosen = [this](size_t index) {
    const TabHost::FormPlace place = host_.TakeForm();
    if (index >= offered_forms_.size()) return;
    const FormEntry entry = offered_forms_[index];
    offered_forms_.clear();
    if (!entry.card) {
      host_.FillForm(place, ToScript(entry));
      return;
    }
    // Only for the user, and never without asking.
    AskUser(entry.Label() + L" for " + DisplayHost(place.origin),
            [this, place, entry](Consent consent) {
              if (consent == Consent::kGiven) {
                host_.FillForm(place, ToScript(entry));
              } else if (consent == Consent::kNoWay) {
                Question question;
                question.title = L"The card was not filled in";
                question.text = L"Set up Windows Hello first: Sill asks it before it gives a card.";
                question.buttons = {L"OK"};
                window_.Ask(std::move(question), [](const std::optional<Answer>&) {});
              }
            });
  };
  callbacks.on_tabs_shown = [this] { OnTabsShown(); };
  callbacks.extension.make_view = [this](HWND parent, ExtensionView::Events events,
                                         std::function<void(std::unique_ptr<ExtensionView>)> made) {
    return host_.MakeExtensionView(parent, std::move(events), std::move(made));
  };
  callbacks.extension.on_open = [this](std::wstring address) {
    ui_thread_.Post([this, address = std::move(address)] { model_.Add(address, true); });
  };
  callbacks.on_extension_key = [this](UINT key, bool repeated) {
    return OnExtensionKey(key, repeated);
  };
  callbacks.on_page_shown = [this] { OnPageShown(); };
  callbacks.panel.on_action = [this](size_t row, int action) { pages_.OnAction(row, action); };
  callbacks.on_suggest = [this](const std::wstring& text) { return pages_.Suggest(text); };
  callbacks.bookmarks = [this]() -> const Bookmarks& { return pages_.bookmarks(); };
  callbacks.on_bookmark_edit = [this](const std::wstring& address) { AskEditBookmark(address); };
  callbacks.on_bookmark_filed = [this](const std::wstring& address, const std::wstring& folder) {
    pages_.FileBookmark(address, folder);
  };
  callbacks.on_bookmark_new_folder = [this](const std::wstring& address) { AskNewFolder(address); };
  callbacks.on_folder_moved = [this](const std::wstring& from, const std::wstring& to) {
    pages_.MoveFolder(from, to);
  };
  callbacks.on_folder = [this](const std::wstring& folder) { ShowFolder(folder); };
  callbacks.on_site_card = [this] { ShowSiteCard(); };
  callbacks.on_folder_open_all = [this](const std::wstring& folder) {
    const Bookmarks& marks = pages_.bookmarks();
    for (const size_t i : marks.In(folder)) OpenBookmark(marks.items()[i].url, true);
  };
  callbacks.on_folder_rename = [this](const std::wstring& folder) { AskRenameFolder(folder); };
  callbacks.on_folder_removed = [this](const std::wstring& folder) { pages_.RemoveFolder(folder); };
  callbacks.on_bookmark = [this](const std::wstring& address, bool background) {
    OpenBookmark(address, background);
  };
  callbacks.on_space = [this](size_t index) {
    const std::vector<SpaceId> strip = Strip();
    if (index < strip.size()) SwitchSpace(strip[index]);
  };
  callbacks.on_space_menu = [this](size_t index, POINT point) { OnSpaceMenu(index, point); };
  callbacks.on_profile_menu = [this](POINT point) { OnProfileMenu(point); };
  callbacks.on_show_tab = [this](TabId id) { ShowTab(id); };
  callbacks.on_bookmark_moved = [this](size_t from, size_t to) { pages_.MoveBookmark(from, to); };
  callbacks.on_bookmark_removed = [this](const std::wstring& address) {
    pages_.RemoveBookmark(address);
  };
  callbacks.on_popover = [this](Popover::Part part, size_t index) { OnPopover(part, index); };
  callbacks.on_popover_moved = [this](size_t from, size_t to) { OnPopoverMoved(from, to); };
  callbacks.on_popover_menu = [this](size_t index, POINT point) {
    if (const std::wstring url = pages_.PopoverUrl(index); !url.empty()) {
      window_.ShowBookmarkMenu(url, point);
    }
  };
  callbacks.on_outside = [this](const std::wstring& uri) { OpenOutside(window_.hwnd(), uri); };
  callbacks.on_permissions = [this] { pages_.OnPermissionsChanged(); };
  callbacks.on_field_closed = [this] { pages_.ForgetSuggestions(); };
  callbacks.panel.on_query = [this](const std::wstring& query) { pages_.OnQuery(query); };
  callbacks.on_message = [this](UINT message, WPARAM wparam, LPARAM, LRESULT* result) {
    return OnMessage(message, wparam, result);
  };
  window_.SetAppearance(settings_.look);
  if (!window_.Create(instance, std::move(callbacks))) return false;
  instance_.Mark(window_.hwnd());
  window_.SetNoticesAlways(options_.test_hooks);
  Pages::Callbacks pages;
  pages.show = [this](PanelPage page, bool fresh) { window_.ShowPanel(std::move(page), fresh); };
  pages.open = [this](const std::wstring& address) { model_.Add(address, true); };
  pages.open_bookmark = [this](const std::wstring& address) { OpenBookmark(address, false); };
  pages.settings_changed = [this] { ApplySettings(); };
  pages.bookmarks_changed = [this] {
    window_.OnBookmarksChanged();
    if (window_.popover_visible() && !extensions_card_ && !site_card_ &&
        pages_.popover_page() == InternalPage::kBookmarks) {
      window_.UpdatePopover(pages_.MakePopover(InternalPage::kBookmarks));
    }
    ForOthers([this](BrowserWindow& other) {
      other.pages_.UseBookmarksOf(pages_);
      other.window_.OnBookmarksChanged();
    });
  };
  pages.history_changed = [this] {
    ForOthers([this](BrowserWindow& other) { other.pages_.OnHistoryChanged(pages_); });
  };
  pages.clear_browsing_data = [this] { return host_.ClearBrowsingData(); };
  pages.allowed_sites = [this] { return host_.AllowedSites(); };
  pages.block_again = [this](const std::wstring& site) { host_.BlockAgain(site); };
  pages.edit_filters = [this] { EditUserFilters(); };
  pages.permissions = [this] { return host_.permissions(); };
  pages.is_default_browser = [] { return IsDefaultBrowser(); };
  pages.make_default_browser = [this] {
    const InstallPlaces places = Places();
    const std::wstring installed = JoinPath(places.programs, L"sill.exe");
    // The one that stays, when there is one.
    if (RegisterBrowser(places, IsInstalled(places) ? installed : ExecutablePath()) &&
        !options_.test_hooks) {
      OpenDefaultSettings();
    }
  };
  pages.ready_update = [this] { return updater_.ready(); };
  pages.is_installed = [this] { return IsInstalled(Places()); };
  pages.install = [this] {
    const std::wstring error = Install(Places());
    pages_.Say(error.empty() ? std::wstring(L"Sill is in the start menu.") : error);
  };
  pages.passwords = [this]() -> const Passwords& { return passwords_; };
  // Only to the user: Windows asks for their PIN, face or finger first, where it can.
  pages.copy_password = [this](const Login& login) {
    AskUser(L"Copy the password for " + DisplayHost(login.origin), [this, login](Consent consent) {
      if (consent == Consent::kRefused) {
        pages_.Say(L"Not copied.");
        return;
      }
      window_.CopySecret(login.password);
      copied_ = login.password;
      ui_thread_.PostDelayed(kSecretMs, [this, password = login.password] {
        window_.ForgetSecret(password);
        if (copied_ == password) copied_.clear();
      });
      pages_.Say(L"Copied. It leaves the clipboard in half a minute.");
    });
  };
  pages.remove_password = [this](const Login& login) {
    passwords_.Remove(login.origin, login.user, login.never);
    SavePasswords();
  };
  pages.forms = [this]() -> const FormData& { return forms_; };
  pages.edit_form = [this](bool card, uint32_t id) { AskForm(card, id); };
  pages.remove_form = [this](uint32_t id) {
    forms_.Remove(id);
    if (!SaveForms()) pages_.Say(L"It could not be written: it will be back at the next start.");
  };
  pages.import_passwords = [this] { ImportPasswords(); };
  pages.import_browser = [this](size_t index) { ImportBrowser(index); };
  pages.extensions = [this]() -> const std::vector<ExtensionInfo>& {
    return host_.extensions().Of(host_.ActiveStore());
  };
  pages.open_extension = [this](const ExtensionInfo& info) { OpenExtension(info); };
  pages.remove_extension = [this](const ExtensionInfo& info) {
    Question question;
    question.title = L"Remove \"" + info.manifest.name + L"\"?";
    question.text = L"With what it kept.";
    question.buttons = {L"Remove", L"Cancel"};
    const std::wstring store = host_.ActiveStore();
    window_.Ask(std::move(question), [this, info, store](const std::optional<Answer>& answer) {
      if (!IsYes(answer)) return;
      host_.extensions().Remove(store, info.item.id,
                                [this, name = info.manifest.name](const std::wstring& error) {
                                  ShowExtensionError(name, error);
                                });
    });
  };
  pages.enable_extension = [this](const ExtensionInfo& info, bool on) {
    host_.extensions().SetEnabled(host_.ActiveStore(), info.item.id, on,
                                  [this, name = info.manifest.name](const std::wstring& error) {
                                    ShowExtensionError(name, error);
                                  });
  };
  pages.spaces = [this]() -> const Spaces& { return spaces_; };
  pages.home_space = [this] { return space_; };
  pages.open_settings = [this] { OpenInternal(kSettingsUrl); };
  pages.edit_bookmark = [this](const std::wstring& address) { AskEditBookmark(address); };
  pages.space_glyph = [](const Space& space) { return kSpaceIcons[space.icon].glyph; };
  pages.space_action = [this](SpaceAction action, uint32_t id) { OnSpaceAction(action, id); };
  pages.refresh_permissions = [this] { host_.RefreshPermissions(); };
  pages.forget_permission = [this](const SitePermission& one) { host_.ForgetPermission(one); };
  pages.window = [this] { return window_.hwnd(); };
  pages_.SetCallbacks(std::move(pages));
  host_.SetStrict(settings_.strict);
  host_.SetCountBlocked(settings_.count_blocked);
  host_.SetColorScheme(settings_.look.theme);
  host_.SetLinkLast(settings_.link_last);
  model_.SetCloseToLast(settings_.close_to_last);
  return true;
}

Session BrowserWindow::ReadSession(SpaceId space) const {
  const std::wstring path = SessionPath(space);
  auto session = LoadSession(path);
  if (!session) {
    // Keep what could not be read: the next save must not destroy it.
    CopyFileW(path.c_str(), (path + L".unreadable").c_str(), FALSE);
    session = LoadSession(path + L".bak");
  }
  if (!session || !settings_.restore_session) session.emplace();
  return std::move(*session);
}

std::wstring BrowserWindow::SessionPath(SpaceId space) const {
  return JoinPath(options_.data_dir, space == kFirstSpace
                                         ? std::wstring(L"session.txt")
                                         : L"session-" + std::to_wstring(space) + L".txt");
}

std::wstring BrowserWindow::StorePath(const wchar_t* name, const std::wstring& store) const {
  return JoinPath(options_.data_dir,
                  std::wstring(name) + (store.empty() ? L"" : L"-") + store + L".txt");
}

std::wstring BrowserWindow::StoreOfTab(TabId id) const {
  const SpaceId space = model_.SpaceOf(id);
  if (space == kPrivateSpace) return kPrivateStore;
  const Space* found = spaces_.FindSpace(space);
  return found ? spaces_.StoreOf(*found) : std::wstring();
}

std::wstring BrowserWindow::HistoryPathOf(TabId id) const {
  const std::wstring store = StoreOfTab(id);
  return store == kPrivateStore ? std::wstring() : StorePath(L"history", store);
}

void BrowserWindow::SaveSpaces() {
  // Apart, as the version before of the other file would give a number again.
  const std::string next = std::to_string(spaces_.next_id());
  if (ReadWholeFile(next_path_) != next) WriteFileAtomic(next_path_, next);
  WriteFileAtomic(spaces_path_, spaces_.Encode());
  for (BrowserWindow* window : app_.Open()) window->OnSpacesChanged();
}

void BrowserWindow::UseStore() {
  const Space& space = ActiveSpace();
  const bool is_private = model_.space() == kPrivateSpace;
  UsePasswords();
  UseForms();
  pages_.SetStore(is_private ? std::wstring() : StorePath(L"history", spaces_.StoreOf(space)),
                  StorePath(L"bookmarks", spaces_.StoreOf(space.profile)));
  window_.OnBookmarksChanged();
}

std::vector<SpaceId> BrowserWindow::Strip() const {
  std::vector<SpaceId> strip;
  for (const Space& space : spaces_.SpacesOf(ActiveSpace().profile)) strip.push_back(space.id);
  if (has_private_) strip.push_back(kPrivateSpace);
  return strip;
}

void BrowserWindow::ShowSpaces() {
  SpaceStrip strip;
  const Space& active = ActiveSpace();
  const Profile* profile = spaces_.FindProfile(active.profile);
  if (profile && !profile->name.empty()) {
    strip.profile = profile->name.substr(0, 1);
    CharUpperBuffW(strip.profile.data(), 1);
  }
  const bool is_private = model_.space() == kPrivateSpace;
  const std::vector<SpaceId> ids = Strip();
  for (const SpaceId id : ids) {
    if (ids.size() < 2) break;
    SpaceTile tile;
    if (const Space* space = spaces_.FindSpace(id)) {
      tile.glyph = kSpaceIcons[space->icon].glyph;
      tile.tint = SpaceTint(space->colour);
      tile.active = !is_private && id == active.id;
      tile.name = space->name;
    } else {
      tile.glyph = kGlyphPrivate;
      tile.tint = SpaceTint(Spaces::kColours - 1);
      tile.active = is_private;
      tile.name = L"Private tabs";
    }
    strip.tiles.push_back(tile);
  }
  const Color tint = SpaceTint(is_private ? Spaces::kColours - 1 : active.colour);
  window_.SetSpaces(std::move(strip), Faded(tint, kWash));
}

void BrowserWindow::SwitchSpace(SpaceId space) {
  if (space == model_.space()) return;
  if (IsElsewhere(space)) {
    ForOthers([space](BrowserWindow& other) {
      if (other.space_ != space) return;
      other.SwitchSpace(space);  // not among the private ones
      other.Activate();
    });
    return;
  }
  if (space != kPrivateSpace) {
    if (!spaces_.SetActive(space)) return;
    space_ = space;
    if (BrowserWindow* other = app_.WindowOf(space); other && other != this) {
      TakeSpace(space, *other);
    } else if (!other) {
      Session session = ReadSession(space);
      sessions_[space];
      model_.RestoreSpace(space, std::move(session.tabs), session.active);
    }
  }
  SaveSession();
  window_.HideExtensionViews();
  model_.SwitchSpace(space);
  UseStore();
  SaveSpaces();
  app_.SaveWindows();
}

void BrowserWindow::ShowTab(TabId id) {
  if (!model_.Find(id)) {
    // It went to another window.
    if (BrowserWindow* other = app_.WindowOfTab(id); other && other != this) {
      other->ShowTab(id);
      other->Activate();
    }
    return;
  }
  SwitchSpace(model_.SpaceOf(id));
  model_.Select(id);
}

void BrowserWindow::TogglePrivate() {
  // They are in one window.
  if (BrowserWindow* other = app_.WindowOf(kPrivateSpace); other && other != this) {
    other->SwitchSpace(kPrivateSpace);
    other->Activate();
    return;
  }
  if (!std::exchange(has_private_, !has_private_)) {
    SwitchSpace(kPrivateSpace);
    return;
  }
  // With its tabs goes everything they left.
  SwitchSpace(space_);
  model_.RemoveSpace(kPrivateSpace);
  downloads_.RemovePrivate();
  host_.ForgetPrivate();
  ShowSpaces();
}

InstallPlaces BrowserWindow::Places() const {
  return options_.test_hooks ? TestPlaces(options_.data_dir) : UserPlaces();
}

void BrowserWindow::UsePasswords() {
  const Space& space = ActiveSpace();
  const std::wstring store = spaces_.StoreOf(space.profile);
  const std::wstring path =
      JoinPath(options_.data_dir,
               std::wstring(L"passwords") + (store.empty() ? L"" : L"-") + store + L".bin");
  if (path == passwords_path_) return;
  passwords_path_ = path;
  passwords_ = {};
  passwords_read_ = true;
  const auto read = [](const std::wstring& from) {
    const auto data = ReadWholeFile(from);
    const auto plain = data ? Unprotect(*data) : std::nullopt;
    return plain ? Passwords::Decode(*plain) : std::nullopt;
  };
  const std::wstring before = path + L".bak";
  if (!FileExists(path) && !FileExists(before)) return;
  auto kept = read(path);
  if (!kept) kept = read(before);
  // Of another user of Windows, or damaged: it stays as it is.
  passwords_read_ = kept.has_value();
  if (kept) passwords_ = std::move(*kept);
}

void BrowserWindow::AskUser(const std::wstring& message, std::function<void(Consent)> done) {
  if (!options_.test_hooks || options_.data_dir == DefaultDataDir()) {
    AskConsent(ui_thread_, window_.hwnd(), message, std::move(done));
    return;
  }
  // The dialog of Windows cannot be answered in the tests: a file says what it would.
  const std::string said = ReadWholeFile(JoinPath(options_.data_dir, L"consent.txt")).value_or("");
  done(said == "given" ? Consent::kGiven : said == "none" ? Consent::kNoWay : Consent::kRefused);
}

void BrowserWindow::UseForms() {
  const std::wstring store = spaces_.StoreOf(ActiveSpace().profile);
  const std::wstring path = JoinPath(
      options_.data_dir, std::wstring(L"forms") + (store.empty() ? L"" : L"-") + store + L".bin");
  if (path == forms_path_) return;
  forms_path_ = path;
  forms_ = {};
  forms_read_ = true;
  const auto read = [](const std::wstring& from) {
    const auto data = ReadWholeFile(from);
    const auto plain = data ? Unprotect(*data) : std::nullopt;
    return plain ? FormData::Decode(*plain) : std::nullopt;
  };
  if (FileExists(path) || FileExists(path + L".bak")) {
    auto kept = read(path);
    if (!kept) kept = read(path + L".bak");
    forms_read_ = kept.has_value();  // of another user of Windows, or damaged: it stays as it is
    if (kept) forms_ = std::move(*kept);
  }
  host_.SetEngineFill(forms_.items().empty());
}

bool BrowserWindow::SaveForms() {
  const auto data = forms_read_ ? Protect(forms_.Encode()) : std::nullopt;
  const bool ok = data && WriteFileAtomic(forms_path_, *data);
  if (ok) DeleteOneFile(forms_path_ + L".bak");  // it has what was removed
  // Two that suggest at once would cover each other.
  host_.SetEngineFill(forms_.items().empty());
  pages_.OnPasswordsChanged();
  if (!ok) return false;
  ForOthers([this](BrowserWindow& other) {
    if (other.forms_path_ != forms_path_) return;
    other.forms_ = forms_;
    other.forms_read_ = forms_read_;
    other.host_.SetEngineFill(forms_.items().empty());
    other.pages_.OnPasswordsChanged();
  });
  return true;
}

void BrowserWindow::AskForm(bool card, uint32_t id) {
  if (!forms_read_) {
    pages_.Say(L"The file of them could not be read, so it is left as it is.");
    return;
  }
  const FormEntry* kept = forms_.Find(id);
  Question question;
  question.title = card   ? (kept ? L"Edit card" : L"New card")
                   : kept ? L"Edit address"
                          : L"New address";
  question.text =
      card ? L"Kept on this PC only, without the code on its back. Windows Hello is asked "
             L"before it is filled in."
           : L"Kept on this PC only, protected by Windows for you.";
  for (const FormField& field : card ? CardFields() : AddressFields()) {
    question.fields.push_back(
        {.label = field.label, .text = kept ? kept->Value(field.name) : std::wstring()});
  }
  question.buttons = {L"Save", L"Cancel"};
  window_.Ask(std::move(question),
              [this, card, id, path = forms_path_](const std::optional<Answer>& answer) {
                if (!IsYes(answer)) return;
                if (path != forms_path_) return;  // another profile is in front by now
                auto entry = MakeEntry(card, answer->fields);
                if (!entry) {
                  pages_.Say(card ? L"Not kept: the number or the date is not right."
                                  : L"Not kept: it needs a name or a street.");
                  return;
                }
                entry->id = id;
                if (!forms_.Put(std::move(*entry))) {
                  pages_.Say(L"Not kept: there are too many.");
                  return;
                }
                pages_.Say(SaveForms() ? L"Kept." : L"It could not be written.");
              });
}

bool BrowserWindow::SavePasswords() {
  const auto data = passwords_read_ ? Protect(passwords_.Encode()) : std::nullopt;
  const bool ok = data && WriteFileAtomic(passwords_path_, *data);
  // The version before has what was removed.
  if (ok) DeleteOneFile(passwords_path_ + L".bak");
  pages_.OnPasswordsChanged();
  if (!ok) return false;  // it may be taken back here
  ForOthers([this](BrowserWindow& other) {
    if (other.passwords_path_ != passwords_path_) return;
    other.passwords_ = passwords_;
    other.passwords_read_ = passwords_read_;
    other.pages_.OnPasswordsChanged();
  });
  return true;
}

void BrowserWindow::OnLogin(TabId id, Login login) {
  // What was entered before may have been a mistake.
  host_.TakeBackStaying(id);
  const uint32_t turn = ++login_turns_[id];
  if (!settings_.save_passwords || !passwords_read_ || !model_.IsHere(id) ||
      passwords_.IsNever(login.origin) || passwords_.Has(login)) {
    return;
  }
  // Once the page that comes after it is there.
  ui_thread_.PostDelayed(kLoginMs, [this, id, turn, login = std::move(login)]() mutable {
    if (running_ && model_.IsHere(id) && login_turns_[id] == turn) AskLogin(id, std::move(login));
  });
}

void BrowserWindow::AskLogin(TabId id, Login login) {
  if (passwords_.IsNever(login.origin) || passwords_.Has(login)) return;
  const std::vector<Login> kept = passwords_.Of(login.origin);
  const bool known = std::ranges::find(kept, login.user, &Login::user) != kept.end();
  Question question;
  question.title = known ? L"Change the password that is kept?" : L"Keep this password?";
  question.text = DisplayHost(login.origin) + (login.user.empty() ? L"" : L", ") + login.user;
  question.buttons = {known ? L"Change" : L"Keep", L"Never here"};
  question.urgent = false;
  question.stays = true;  // it outlives the page that it was sent from
  const std::wstring path = passwords_path_;
  host_.Ask(id, std::move(question),
            [this, path, login = std::move(login)](std::optional<Answer> answer) {
              if (!answer || path != passwords_path_) return;
              const Passwords before = passwords_;
              if (answer->button == 0) {
                Login kept_one = login;
                kept_one.time = UnixNow();
                passwords_.Put(std::move(kept_one));
              } else {
                passwords_.SetNever(login.origin);
              }
              if (SavePasswords()) return;
              passwords_ = before;
              ShowExtensionError(L"The password was not kept", L"Its file could not be written.");
            });
}

void BrowserWindow::ImportPasswords() {
  PickFile(window_.hwnd(), L"CSV", L"*.csv",
           [this, alive = std::weak_ptr<int>(alive_)](std::optional<std::wstring> path) {
             if (alive.expired() || !path) return;
             const auto text = ReadWholeFile(*path);
             auto read = text ? LoginsFromCsv(*text) : std::nullopt;
             if (!read) {
               pages_.Say(L"The file could not be read, or its columns are not known.");
               return;
             }
             size_t count = 0;
             for (Login& login : read->logins) {
               // What is kept here may be newer.
               const std::vector<Login> kept = passwords_.Of(login.origin);
               if (std::ranges::find(kept, login.user, &Login::user) != kept.end()) {
                 read->skipped += passwords_.Has(login) ? 0 : 1;
                 continue;
               }
               login.time = UnixNow();
               passwords_.Put(std::move(login));
               ++count;
             }
             if (count > 0 && !SavePasswords()) {
               pages_.Say(L"They could not be kept.");
               return;
             }
             std::wstring note = std::to_wstring(count) + L" passwords were added.";
             if (read->skipped > 0) {
               note += L" " + std::to_wstring(read->skipped) +
                       L" were left out, as others are kept or they "
                       L"could not be understood.";
             } else {
               note += L" The file still has them: it can be deleted.";
             }
             pages_.Say(std::move(note));
           });
}

void BrowserWindow::ImportBrowser(size_t index) {
  const std::vector<OtherBrowser> browsers = OtherBrowsers();
  if (index >= browsers.size()) return;
  constexpr int kImportDays = 90;
  const std::vector<ImportedBookmark> bookmarks = BookmarksOf(browsers[index]);
  std::vector<Visit> history = HistoryOf(browsers[index], kImportDays);
  if (bookmarks.empty() && history.empty()) {
    pages_.Say(L"Nothing could be read. If that browser is open, close it and try again.");
    return;
  }
  const size_t count = pages_.ImportBookmarks(bookmarks);
  pages_.ImportHistory(std::move(history));
  pages_.Say(std::to_wstring(count) + L" bookmarks were added, and the history.");
}

void BrowserWindow::OnTabsShown() {
  const Tab* tab = model_.Find(model_.active_id());
  auto item = tab ? StoreItemOf(tab->url) : std::nullopt;
  if (item && (model_.space() == kPrivateSpace ||
               host_.extensions().IsInstalled(host_.ActiveStore(), item->id))) {
    item.reset();
  }
  const bool same =
      item.has_value() == store_item_.has_value() && (!item || item->id == store_item_->id);
  store_item_ = std::move(item);
  if (same && !adding_) return;
  const bool bringing = adding_ && store_item_ && store_item_->id == adding_id_;
  window_.SetPageButton(bringing ? L"Bringing it\u2026" : store_item_ ? L"Add to Sill" : L"");
}

void BrowserWindow::AddExtension() {
  if (!store_item_ || std::exchange(adding_, true)) return;
  adding_id_ = store_item_->id;
  OnTabsShown();
  const std::wstring store = host_.ActiveStore();
  host_.extensions().Fetch(
      *store_item_, [this, store](std::optional<ExtensionInfo> info, const std::wstring& error) {
        adding_ = false;
        store_item_.reset();
        window_.SetPageButton({});
        OnTabsShown();
        if (!info) {
          ShowExtensionError(L"The extension was not added", error);
          return;
        }
        Question question;
        question.title = L"Add \"" + info->manifest.name + L"\"?";
        for (const std::wstring& ability : info->manifest.abilities) {
          question.text += (question.text.empty() ? L"It may:\n" : L"\n") + (L"\u2022 " + ability);
        }
        if (question.text.empty()) question.text = L"It asks for nothing special.";
        question.buttons = {L"Add", L"Cancel"};
        window_.Ask(
            std::move(question), [this, store, info = *info](const std::optional<Answer>& answer) {
              if (!IsYes(answer)) return;
              host_.extensions().Install(
                  store, info, [this, name = info.manifest.name](const std::wstring& failed) {
                    ShowExtensionError(name, failed);
                  });
            });
      });
}

void BrowserWindow::ShowExtensionError(const std::wstring& name, const std::wstring& error) {
  if (error.empty()) return;
  // Not inside the engine's own call.
  ui_thread_.Post([this, name, error] {
    if (!running_) return;
    Question question;
    question.title = name;
    question.text = error;
    question.buttons = {L"OK"};
    window_.Ask(std::move(question), [](const std::optional<Answer>&) {});
  });
}

void BrowserWindow::OpenExtension(const ExtensionInfo& info) {
  const std::wstring base = L"chrome-extension://" + FromUtf8(info.item.id) + L"/";
  if (!info.enabled) {
    pages_.OpenExtensions();
  } else if (!info.manifest.popup.empty()) {
    if (host_.ActiveStatus() == PageStatus::kLive || host_.live_count() > 0) {
      window_.ShowExtension(base + FromUtf8(info.manifest.popup));
    }
  } else if (!info.manifest.side_panel.empty()) {
    OpenSidePanel(info);
  } else {
    const auto options = [this, page = info.manifest.options, base] {
      if (!page.empty()) model_.Add(base + FromUtf8(page), true);
    };
    const Tab* tab = model_.Find(model_.active_id());
    if (!info.manifest.worker || !tab || host_.ActiveStatus() != PageStatus::kLive) {
      options();
      return;
    }
    window_.HidePopover();
    host_.extension_events().Click(FromUtf8(info.item.id), tab->url, [options](bool heard) {
      if (!heard) options();
    });
  }
}

bool BrowserWindow::OnExtensionKey(UINT key, bool repeated) {
  const Tab* tab = model_.Find(model_.active_id());
  if (!tab || model_.space() == kPrivateSpace || host_.ActiveStatus() != PageStatus::kLive) {
    return false;
  }
  const bool control = GetKeyState(VK_CONTROL) < 0;
  const bool alt = GetKeyState(VK_MENU) < 0;
  const bool shift = GetKeyState(VK_SHIFT) < 0;
  for (const ExtensionInfo& info : host_.extensions().Of(host_.ActiveStore())) {
    if (!info.enabled) continue;
    for (const ExtensionCommand& command : info.manifest.commands) {
      if (command.key != key || command.control != control || command.alt != alt ||
          command.shift != shift) {
        continue;
      }
      if (command.name != kActionCommand && !info.manifest.worker) continue;  // nobody to tell
      if (!repeated) RunExtensionCommand(info, command.name);
      return true;
    }
  }
  return false;
}

void BrowserWindow::RunExtensionCommand(const ExtensionInfo& info, const std::string& name) {
  // Later, as the key may come from inside a call of the engine.
  ui_thread_.Post([this, info, name, id = model_.active_id()] {
    const Tab* tab = model_.Find(model_.active_id());
    if (!running_ || !tab || tab->id != id || host_.ActiveStatus() != PageStatus::kLive) return;
    if (name == kActionCommand) {
      OpenExtension(info);
    } else if (info.manifest.worker) {
      host_.extension_events().Shortcut(FromUtf8(info.item.id), name, tab->url, nullptr);
    }
  });
}

void BrowserWindow::OpenSidePanel(const ExtensionInfo& info) {
  if (!info.enabled || info.manifest.side_panel.empty()) return;
  if (info.manifest.side_panel.find("..") != std::string::npos) return;
  // Its page is made in the store in front, which needs the engine running.
  if (host_.ActiveStatus() != PageStatus::kLive && host_.live_count() == 0) return;
  window_.ShowSidePanel(L"chrome-extension://" + FromUtf8(info.item.id) + L"/" +
                        FromUtf8(info.manifest.side_panel));
  window_.HidePopover();
}

PopoverPage BrowserWindow::ExtensionsCard() {
  PopoverPage page;
  page.title = L"Extensions";
  page.empty = L"None yet";
  page.all = L"Manage";
  if (model_.space() == kPrivateSpace) return page;
  for (const ExtensionInfo& info : host_.extensions().Of(host_.ActiveStore())) {
    const std::wstring key = ExtensionIconKey(info.item.id);
    if (info.manifest.icon.find("..") == std::string::npos) {
      if (const auto png = ReadWholeFile(JoinPath(info.folder, FromUtf8(info.manifest.icon)))) {
        window_.SetExtensionIcon(key, *png);
      }
    }
    page.items.push_back({.text = info.manifest.name,
                          .detail = info.enabled ? FromUtf8(info.version) : L"Off",
                          .icon_url = key});
    // One with a popup opens that, and has its side panel beside it.
    if (info.enabled && !info.manifest.popup.empty() && !info.manifest.side_panel.empty()) {
      page.items.back().side = L"\uE89F";
      page.items.back().side_name = L"Side panel";
    }
  }
  return page;
}

void BrowserWindow::OnProfileMenu(POINT point) {
  enum { kNewSpace = 1, kNewProfile, kPrivateTabs, kManage, kProfileFirst };
  std::vector<MenuItem> items;
  for (const Profile& profile : spaces_.profiles()) {
    items.push_back(Item(kProfileFirst + static_cast<int>(profile.id), profile.name,
                         profile.id == ActiveSpace().profile));
  }
  items.push_back(MenuLine());
  items.push_back(Item(kNewSpace, L"New space"));
  items.push_back(Item(kNewProfile, L"New profile"));
  items.push_back(Item(kPrivateTabs, !has_private_ ? L"Private tabs" : L"Close the private tabs"));
  items.back().keys = L"Ctrl+Shift+N";
  items.push_back(MenuLine());
  items.push_back(Item(kManage, L"Profiles and spaces"));
  window_.ShowMenu(std::move(items), point, [this](std::optional<int> chosen) {
    if (!chosen) return;
    if (*chosen == kNewSpace) AskNewSpace(ActiveSpace().profile);
    if (*chosen == kNewProfile) AskNewProfile();
    if (*chosen == kPrivateTabs) TogglePrivate();
    if (*chosen == kManage) pages_.OpenSpaces();
    if (*chosen >= kProfileFirst) {
      const auto profile = static_cast<ProfileId>(*chosen - kProfileFirst);
      if (spaces_.FindProfile(profile)) SwitchSpace(spaces_.LastOf(profile));
    }
  });
}

void BrowserWindow::OnSpaceMenu(size_t index, POINT point) {
  const std::vector<SpaceId> strip = Strip();
  if (index >= strip.size()) return;
  const SpaceId id = strip[index];
  if (id == kPrivateSpace) {
    window_.ShowMenu({Item(1, L"Close the private tabs")}, point,
                     [this](std::optional<int> chosen) {
                       if (chosen && has_private_) TogglePrivate();
                     });
    return;
  }
  const Space* space = spaces_.FindSpace(id);
  if (!space) return;
  constexpr int kIconFirst = 100;
  constexpr int kColourFirst = 200;
  enum { kRename = 1, kEarlier, kLater, kDelete, kIcons, kColours, kWindow };
  MenuItem icons = Item(kIcons, L"Icon");
  for (int i = 0; i < Spaces::kIcons; ++i) {
    icons.children.push_back(Item(kIconFirst + i, kSpaceIcons[i].name, space->icon == i));
  }
  MenuItem colours = Item(kColours, L"Colour");
  for (int i = 0; i < Spaces::kColours; ++i) {
    colours.children.push_back(Item(kColourFirst + i, kSpaceColours[i], space->colour == i));
  }
  const size_t count = spaces_.SpacesOf(space->profile).size();
  // The window that shows it needs another one to show.
  const std::vector<Space> own = spaces_.SpacesOf(space->profile);
  const bool may =
      !IsElsewhere(id) && (id != space_ || std::ranges::any_of(own, [this](const Space& other) {
                             return other.id != space_ && !IsElsewhere(other.id);
                           }));
  window_.ShowMenu(
      {Item(kWindow, L"Open in a new window", false, may), MenuLine(), Item(kRename, L"Rename"),
       icons, colours, MenuLine(), Item(kEarlier, L"Move before", false, index > 0),
       Item(kLater, L"Move after", false, index + 1 < count), MenuLine(),
       Item(kDelete, L"Delete", false, count > 1)},
      point, [this, id, index](std::optional<int> chosen) {
        const Space* current = spaces_.FindSpace(id);
        if (!chosen || !current) return;
        if (*chosen == kWindow) {
          app_.OpenWindow(id, SW_SHOWNORMAL);
          return;
        }
        if (*chosen == kRename) AskRename(id);
        if (*chosen == kDelete) AskDeleteSpace(id);
        if (*chosen == kEarlier) spaces_.MoveSpace(id, index - 1);
        if (*chosen == kLater) spaces_.MoveSpace(id, index + 1);
        if (*chosen >= kColourFirst) {
          spaces_.SetLook(id, *chosen - kColourFirst, current->icon);
        } else if (*chosen >= kIconFirst) {
          spaces_.SetLook(id, current->colour, *chosen - kIconFirst);
        }
        SaveSpaces();
      });
}

void BrowserWindow::AskNewSpace(ProfileId profile) {
  Question question = NameQuestion(L"New space", L"A set of tabs of its own.", {});
  question.check = L"Signed in apart from the rest of the profile";
  question.buttons = {L"Create", L"Cancel"};
  window_.Ask(std::move(question), [this, profile](const std::optional<Answer>& answer) {
    if (!IsYes(answer)) return;
    const SpaceId id = spaces_.AddSpace(profile, answer->fields[0], answer->checked);
    if (id == 0) return;
    const size_t count = spaces_.SpacesOf(profile).size();
    spaces_.SetLook(id, 0, static_cast<int>(count - 1) % Spaces::kIcons);
    SwitchSpace(id);
  });
}

void BrowserWindow::AskNewProfile() {
  Question question =
      NameQuestion(L"New profile", L"With sign-ins, history and bookmarks of its own.", {});
  question.buttons = {L"Create", L"Cancel"};
  window_.Ask(std::move(question), [this](const std::optional<Answer>& answer) {
    if (!IsYes(answer)) return;
    if (const SpaceId id = spaces_.AddProfile(answer->fields[0]); id != 0) SwitchSpace(id);
  });
}

void BrowserWindow::AskRename(SpaceId space) {
  const Space* found = spaces_.FindSpace(space);
  if (!found) return;
  window_.Ask(NameQuestion(L"Rename the space", {}, found->name),
              [this, space](const std::optional<Answer>& answer) {
                if (!IsYes(answer)) return;
                spaces_.RenameSpace(space, answer->fields[0]);
                SaveSpaces();
              });
}

void BrowserWindow::AskRenameProfile(ProfileId profile) {
  const Profile* found = spaces_.FindProfile(profile);
  if (!found) return;
  window_.Ask(NameQuestion(L"Rename the profile", {}, found->name),
              [this, profile](const std::optional<Answer>& answer) {
                if (!IsYes(answer)) return;
                spaces_.RenameProfile(profile, answer->fields[0]);
                SaveSpaces();
              });
}

void BrowserWindow::AskDeleteSpace(SpaceId space) {
  const Space* found = spaces_.FindSpace(space);
  if (!found || spaces_.SpacesOf(found->profile).size() < 2) return;
  Question question;
  question.title = L"Delete \"" + found->name + L"\"?";
  question.text = found->apart ? L"Its tabs are closed, and its sign-ins and history erased."
                               : L"Its tabs are closed.";
  question.buttons = {L"Delete", L"Cancel"};
  window_.Ask(std::move(question), [this, space](const std::optional<Answer>& answer) {
    const Space* gone = spaces_.FindSpace(space);
    if (!IsYes(answer) || !gone) return;
    if (SaidElsewhere(space)) return;
    const Space copy = *gone;
    if (ActiveSpace().id == space) {
      const std::vector<Space> own = spaces_.SpacesOf(copy.profile);
      const auto other = std::ranges::find_if(
          own, [this, space](const Space& s) { return s.id != space && !IsElsewhere(s.id); });
      if (other == own.end()) {
        SaidElsewhere(own.front().id == space ? own.back().id : own.front().id);
        return;
      }
      SwitchSpace(other->id);
    }
    spaces_.SetActive(space_);
    BrowserWindow* const owner = app_.WindowOf(space);
    if (!spaces_.RemoveSpace(space)) return;
    if (owner) owner->model_.RemoveSpace(space);
    sessions_.erase(space);
    EraseFile(SessionPath(space));
    if (copy.apart) EraseStore(spaces_.StoreOf(copy));
    SaveSpaces();
  });
}

void BrowserWindow::AskDeleteProfile(ProfileId profile) {
  const Profile* found = spaces_.FindProfile(profile);
  if (!found || profile == kFirstProfile) return;
  Question question;
  question.title = L"Delete \"" + found->name + L"\"?";
  question.text = L"Its tabs are closed, and its sign-ins, history and bookmarks erased.";
  question.buttons = {L"Delete", L"Cancel"};
  window_.Ask(std::move(question), [this, profile](const std::optional<Answer>& answer) {
    if (!IsYes(answer) || !spaces_.FindProfile(profile)) return;
    const std::vector<Space> own = spaces_.SpacesOf(profile);
    for (const Space& one : own) {
      if (SaidElsewhere(one.id)) return;
    }
    if (ActiveSpace().profile == profile) {
      const std::vector<Space> others = spaces_.SpacesOf(kFirstProfile);
      const SpaceId last = spaces_.LastOf(kFirstProfile);
      const auto free =
          std::ranges::find_if(others, [this](const Space& one) { return !IsElsewhere(one.id); });
      if (free == others.end()) {
        SaidElsewhere(last);
        return;
      }
      SwitchSpace(IsElsewhere(last) ? free->id : last);
    }
    spaces_.SetActive(space_);
    if (!spaces_.RemoveProfile(profile)) return;
    for (const Space& space : own) {
      if (BrowserWindow* owner = app_.WindowOf(space.id)) owner->model_.RemoveSpace(space.id);
      sessions_.erase(space.id);
      EraseFile(SessionPath(space.id));
      if (space.apart) EraseStore(spaces_.StoreOf(space));
    }
    EraseStore(spaces_.StoreOf(profile));
    EraseFile(StorePath(L"bookmarks", spaces_.StoreOf(profile)));
    EraseFile(JoinPath(options_.data_dir, L"passwords-" + spaces_.StoreOf(profile) + L".bin"));
    EraseFile(JoinPath(options_.data_dir, L"forms-" + spaces_.StoreOf(profile) + L".bin"));
    SaveSpaces();
  });
}

void BrowserWindow::EraseStore(const std::wstring& store) {
  if (store.empty()) return;
  EraseFile(StorePath(L"history", store));
  // Written down until it is done: the engine may not run, or Sill may be closed first.
  std::vector<std::wstring> stores = LinesOf(erase_path_);
  if (std::ranges::find(stores, store) == stores.end()) {
    stores.push_back(store);
    WriteLines(erase_path_, stores);
  }
  host_.DeleteStore(store, [this, store] {
    std::vector<std::wstring> left = LinesOf(erase_path_);
    std::erase(left, store);
    WriteLines(erase_path_, left);
  });
}

void BrowserWindow::OnSpaceAction(SpaceAction action, uint32_t id) {
  switch (action) {
    case SpaceAction::kOpen:
      SwitchSpace(id);
      break;
    case SpaceAction::kRename:
      AskRename(id);
      break;
    case SpaceAction::kDelete:
      AskDeleteSpace(id);
      break;
    case SpaceAction::kNew:
      AskNewSpace(id);
      break;
    case SpaceAction::kRenameProfile:
      AskRenameProfile(id);
      break;
    case SpaceAction::kDeleteProfile:
      AskDeleteProfile(id);
      break;
    case SpaceAction::kNewProfile:
      AskNewProfile();
      break;
  }
}

std::wstring UserFiltersPath(const Options& options) {
  return JoinPath(options.data_dir, L"my-filters.txt");
}

void BrowserWindow::EditUserFilters() {
  const std::wstring path = UserFiltersPath(options_);
  if (!FileExists(path)) {
    WriteFileAtomic(
        path,
        "! Your own filters, one on each line, written as in the lists. They count once\r\n"
        "! you save this file and come back to Sill.\r\n"
        "! ||ads.example.com^       blocks a site\r\n"
        "! example.com##.banner     hides what this selector finds on a site\r\n");
  }
  OpenPath(window_.hwnd(), path);
}

void BrowserWindow::ApplySettings() {
  WriteFileAtomic(settings_path_, EncodeSettings(settings_));
  UseSettings();
  host_.SetStrict(settings_.strict);
  if (options_.filter_lists.empty()) host_.SetFilterLists(ListAddresses(settings_));
  downloads_.Configure(settings_.download_dir, settings_.ask_where);
  ForOthers([](BrowserWindow& other) {
    other.UseSettings();
    other.pages_.OnExtensionsChanged();
  });
}

void BrowserWindow::OnPageShown() {
  const Tab* tab = model_.Find(model_.active_id());
  const InternalPage page = tab ? InternalPageOf(tab->url) : InternalPage::kNone;
  const TabId id = page == InternalPage::kNone ? kNoTab : model_.active_id();
  if (page == shown_page_ && id == shown_tab_) return;
  shown_page_ = page;
  shown_tab_ = id;
  if (page == InternalPage::kNone) window_.HidePanel();
  pages_.Show(page);
}

void BrowserWindow::OpenInternal(const wchar_t* url) {
  for (const Tab& tab : model_.tabs()) {
    if (tab.url == url) {
      model_.Select(tab.id);
      return;
    }
  }
  const Tab* active = model_.Find(model_.active_id());
  // The settings are after all the tabs.
  const bool last = std::wstring_view(url) == kSettingsUrl;
  const bool here = active && active->IsBlank();
  const TabId id = here ? active->id : model_.Add({}, true, last);
  if (here && last) model_.Move(id, model_.tabs().size() - 1);
  host_.Navigate(id, url);
  window_.HideField();
}

void BrowserWindow::ShowPopover(InternalPage page) {
  if (page == InternalPage::kExtensions) {
    if (window_.extension_visible()) return;
    if (extensions_card_ && window_.popover_just_hidden()) return;
    extensions_card_ = true;
    site_card_ = false;
    window_.ShowPopover(page, ExtensionsCard(), false);
    return;
  }
  extensions_card_ = false;
  const bool was_site = std::exchange(site_card_, false);
  if (!pages_.popover_folder().empty()) {  // a folder's card is another one
    pages_.SetPopoverFolder({});
    window_.ShowPopover(page, pages_.MakePopover(page), false);
    return;
  }
  const bool same = pages_.popover_page() == page && !was_site;
  if (same && window_.popover_visible() && !window_.popover_brief()) {
    window_.HidePopover();  // asked for twice: the whole list
    OnPopover(Popover::Part::kAll, 0);
    return;
  }
  if (same && window_.popover_just_hidden()) return;  // by this very click
  window_.ShowPopover(page, pages_.MakePopover(page), false);
}

void BrowserWindow::ShowSiteCard() {
  const bool was = site_card_;
  extensions_card_ = false;
  site_card_ = true;
  if (was && window_.popover_visible()) {
    window_.HidePopover();
    return;
  }
  if (was && window_.popover_just_hidden()) return;  // by this very click
  host_.RefreshPermissions();
  window_.ShowSiteCard(MakeSiteCard());
}

PopoverPage BrowserWindow::MakeSiteCard() {
  using Does = SiteRow::Does;
  site_rows_.clear();
  PopoverPage page;
  const Tab* tab = model_.Find(model_.active_id());
  if (!tab) return page;
  const std::wstring origin = OriginOf(tab->url);
  page.title = DisplayHost(tab->url);
  page.all = L"All site settings";
  const auto add = [&](PopoverItem item, Does does, SitePermission permission = {}) {
    page.items.push_back(std::move(item));
    site_rows_.push_back({does, std::move(permission)});
  };
  const bool secure = tab->url.starts_with(L"https://");
  add({.text = secure ? L"Connection is secure" : L"Connection is not secure",
       .glyph = secure ? L"" : L"",
       .plain = true},
      Does::kNothing);
  const bool blocking = !host_.IsBlockingOff(tab->url);
  const uint32_t blocked = blocking ? host_.BlockedOn(tab->id) : 0;
  add({.text = L"Block ads and trackers",
       .detail =
           blocked == 0 ? std::wstring() : std::to_wstring(blocked) + L" stopped on this page",
       .glyph = L"",
       .toggle = blocking ? 1 : 0},
      Does::kBlocking);
  add({.text = L"Sound", .glyph = tab->muted ? L"" : L"", .toggle = tab->muted ? 0 : 1},
      Does::kSound);
  add({.text = L"Floating video", .detail = L"Over the other windows", .glyph = L"\uE8A7"},
      Does::kFloat);
  add({.text = L"Reading view", .detail = L"Only the text of the article", .glyph = L"\uE736"},
      Does::kRead);
  for (const SitePermission& one : host_.permissions()) {
    if (OriginOf(one.origin) != origin) continue;
    add({.text = one.name,
         .detail = one.allowed ? L"Allowed" : L"Blocked",
         .side = L"",
         .side_name = L"Ask again",
         .glyph = L""},
        Does::kForget, one);
  }
  if (const double zoom = host_.ActiveZoom(); zoom < 0.999 || zoom > 1.001) {
    add({.text = L"Zoom",
         .detail = std::to_wstring(static_cast<int>(zoom * 100 + 0.5)) + L"%",
         .side = L"",
         .side_name = L"Reset zoom",
         .glyph = L""},
        Does::kZoom);
  }
  const bool cleared = site_cleared_ == origin;
  add({.text = L"Cookies and site data",
       .detail = cleared ? L"Cleared" : L"What this site stored",
       .side = cleared ? L"" : L"",
       .side_name = L"Clear",
       .glyph = L""},
      Does::kClear);
  return page;
}

void BrowserWindow::OnSiteCard(Popover::Part part, size_t index) {
  using Does = SiteRow::Does;
  if (part == Popover::Part::kAll) {
    OpenInternal(kSettingsUrl);
    return;
  }
  const Tab* tab = model_.Find(model_.active_id());
  if (!tab || index >= site_rows_.size()) return;
  const SiteRow row = site_rows_[index];
  switch (row.does) {
    case Does::kBlocking:
      host_.ToggleBlocking();
      break;
    case Does::kSound:
      host_.SetMuted(tab->id, !tab->muted);
      break;
    case Does::kFloat:
      host_.ToggleFloatingVideo(tab->id);
      window_.HidePopover();
      break;
    case Does::kRead:
      host_.ToggleReadingView(tab->id, window_.dark());
      window_.HidePopover();
      break;
    case Does::kForget:
      host_.ForgetPermission(row.permission);
      break;
    case Does::kZoom:
      host_.ResetZoom();
      break;
    case Does::kClear:
      host_.ClearSiteData(OriginOf(tab->url));
      site_cleared_ = OriginOf(tab->url);
      break;
    case Does::kNothing:
      break;
  }
  if (window_.popover_visible()) window_.UpdatePopover(MakeSiteCard());
}

void BrowserWindow::OnPopover(Popover::Part part, size_t index) {
  if (site_card_) {
    OnSiteCard(part, index);
    return;
  }
  if (extensions_card_) {
    const std::vector<ExtensionInfo>& all = host_.extensions().Of(host_.ActiveStore());
    if (part == Popover::Part::kAll) {
      pages_.OpenExtensions();
    } else if (index < all.size() && part == Popover::Part::kSide) {
      OpenSidePanel(all[index]);
    } else if (index < all.size()) {
      OpenExtension(ExtensionInfo(all[index]));
    }
    return;
  }
  const InternalPage page = pages_.popover_page();
  if (part == Popover::Part::kAll) {
    OpenInternal(page == InternalPage::kHistory     ? kHistoryUrl
                 : page == InternalPage::kDownloads ? kDownloadsUrl
                                                    : kBookmarksUrl);
    return;
  }
  pages_.OnPopover(part == Popover::Part::kSide, index);
  if (window_.popover_visible()) window_.UpdatePopover(pages_.MakePopover(page));
}

void BrowserWindow::OnPopoverMoved(size_t from, size_t to) {
  pages_.MoveInPopover(from, to);
  // Also when it could not be saved: then they go back.
  window_.UpdatePopover(pages_.MakePopover(InternalPage::kBookmarks));
}

void BrowserWindow::OpenBookmark(std::wstring url, bool background) {
  // In the tab in front, also when another one has the page already.
  if (const Tab* active = model_.Find(model_.active_id()); active && !background) {
    host_.Navigate(active->id, std::move(url));
    window_.HideField();
    return;
  }
  model_.Add(std::move(url), !background, true);
}

void BrowserWindow::ShowFolder(const std::wstring& folder) {
  extensions_card_ = false;
  const bool same = pages_.popover_page() == InternalPage::kBookmarks &&
                    pages_.popover_folder() == folder && !std::exchange(site_card_, false);
  if (same && window_.popover_visible() && !window_.popover_brief()) {
    window_.HidePopover();
    return;
  }
  if (same && window_.popover_just_hidden()) return;  // by this very click
  pages_.SetPopoverFolder(folder);
  window_.ShowFolderCard(folder, pages_.MakePopover(InternalPage::kBookmarks));
}

void BrowserWindow::AskEditBookmark(const std::wstring& url) {
  const Bookmarks& marks = pages_.bookmarks();
  const auto it = std::ranges::find(marks.items(), url, &Visit::url);
  if (it == marks.items().end()) return;
  const size_t index = static_cast<size_t>(it - marks.items().begin());
  AskBookmark(url, {it->title, url, marks.FolderOf(index)}, DisplayHost(url));
}

void BrowserWindow::AskBookmark(const std::wstring& url, std::vector<std::wstring> fields,
                                std::wstring note) {
  Question question = NameQuestion(L"Edit bookmark", std::move(note), std::move(fields[0]));
  question.fields.push_back({.label = L"Address", .text = std::move(fields[1])});
  question.fields.push_back(
      {.label = L"Folder", .text = std::move(fields[2]), .options = pages_.bookmarks().folders()});
  question.buttons = {L"Save", L"Cancel"};
  window_.Ask(std::move(question), [this, url](const std::optional<Answer>& answer) {
    if (!IsYes(answer)) return;
    const std::vector<std::wstring>& typed = answer->fields;
    const std::optional<std::wstring> address =
        typed[1] == url ? url : Bookmarks::AddressOf(typed[1]);
    if (!address) {
      AskBookmark(url, typed, L"That is not the address of a web page.");
    } else if (*address != url && pages_.bookmarks().Contains(*address)) {
      AskBookmark(url, typed, L"Another bookmark has that address.");
    } else {
      pages_.EditBookmark(url, *address, typed[0], typed[2]);
    }
  });
}

void BrowserWindow::AskNewFolder(const std::wstring& url) {
  Question question = NameQuestion(L"New folder", L"The bookmark goes into it.", {});
  question.buttons = {L"Create", L"Cancel"};
  window_.Ask(std::move(question), [this, url](const std::optional<Answer>& answer) {
    if (!IsYes(answer)) return;
    const std::wstring name = Bookmarks::FolderName(answer->fields[0]);
    if (!name.empty()) pages_.FileBookmark(url, name);
  });
}

void BrowserWindow::AskRenameFolder(const std::wstring& folder) {
  Question question =
      NameQuestion(L"Rename folder", L"A folder of that name takes these in.", folder);
  window_.Ask(std::move(question), [this, folder](const std::optional<Answer>& answer) {
    if (IsYes(answer)) pages_.RenameFolder(folder, answer->fields[0]);
  });
}

void BrowserWindow::SaveSession() {
  if (!running_) return;
  if (save_pending_) KillTimer(window_.hwnd(), kSaveTimer);
  save_pending_ = false;
  for (auto& [space, saved] : sessions_) {
    const std::vector<Tab>* tabs = model_.TabsOf(space);
    if (!tabs) continue;
    std::string data = EncodeSession(*tabs, model_.ActiveIndexOf(space));
    if (data == saved) continue;
    if (WriteFileAtomic(SessionPath(space), data)) saved = std::move(data);
  }
}

void BrowserWindow::OnTabsChanged() {
  if (!running_) return;
  // The last private tab closed ends the private tabs, as closing their window would.
  if (model_.TakeEmptied() && model_.space() == kPrivateSpace) {
    ui_thread_.Post([this] {
      if (running_ && has_private_ && model_.space() == kPrivateSpace) TogglePrivate();
    });
  }
  if (!save_pending_) {
    save_pending_ = true;
    SetCoalescableTimer(window_.hwnd(), kSaveTimer, kSaveDelayMs, nullptr, kTimerToleranceMs);
  }
  const auto pages =
      std::ranges::count_if(model_.tabs(), [](const Tab& t) { return !t.IsBlank(); });
  if (!maintaining_ && pages > 1) {
    maintaining_ = true;
    SetCoalescableTimer(window_.hwnd(), kMaintainTimer, kMaintainPeriodMs, nullptr,
                        kTimerToleranceMs);
  }
}

void BrowserWindow::OnCommand(Command command) {
  switch (command) {
    case Command::kNewTab: {
      const Tab* active = model_.Find(model_.active_id());
      if (active && active->IsBlank()) {
        window_.ShowField();  // one blank tab is enough
      } else {
        model_.Add({}, true, settings_.new_tab_last);
      }
      break;
    }
    case Command::kCloseTab:
      host_.Close(model_.active_id());
      break;
    case Command::kReopenTab:
      model_.ReopenClosed();
      break;
    case Command::kNextTab:
      model_.SelectOffset(1);
      break;
    case Command::kPreviousTab:
      model_.SelectOffset(-1);
      break;
    case Command::kFocusField:
      window_.ShowField();
      break;
    case Command::kToggleBlocking:
      host_.ToggleBlocking();
      break;
    case Command::kReload:
      host_.Reload();
      break;
    case Command::kBack:
      host_.GoBack();
      break;
    case Command::kForward:
      host_.GoForward();
      break;
    case Command::kHistory:
      OpenInternal(kHistoryUrl);
      break;
    case Command::kDownloads:
      OpenInternal(kDownloadsUrl);
      break;
    case Command::kSettings:
      OpenInternal(kSettingsUrl);
      break;
    case Command::kBookmarks:
      OpenInternal(kBookmarksUrl);
      break;
    case Command::kShowHistory:
      ShowPopover(InternalPage::kHistory);
      break;
    case Command::kShowDownloads:
      ShowPopover(InternalPage::kDownloads);
      break;
    case Command::kShowBookmarks:
      ShowPopover(InternalPage::kBookmarks);
      break;
    case Command::kFind:
      window_.ShowFind();
      break;
    case Command::kFindNext:
      window_.StepFind(true);
      break;
    case Command::kFindPrevious:
      window_.StepFind(false);
      break;
    case Command::kDevTools:
      host_.ToggleDevTools();
      break;
    case Command::kShowExtensions:
      ShowPopover(InternalPage::kExtensions);
      break;
    case Command::kAddExtension:
      AddExtension();
      break;
    case Command::kPrivate:
      TogglePrivate();
      break;
    case Command::kZoomReset:
      host_.ResetZoom();
      break;
    case Command::kIgnoreProblem:
      host_.IgnoreProblem();
      break;
    case Command::kToggleBookmark:
      if (const Tab* active = model_.Find(model_.active_id())) {
        pages_.ToggleBookmark(active->url, active->title);
      }
      break;
    case Command::kSelectLastTab:
      model_.SelectIndex(model_.tabs().size() - 1);
      break;
    default:
      if (command >= Command::kSelectSpace1 && command <= Command::kSelectSpaceLast) {
        const std::vector<SpaceId> strip = Strip();
        const size_t index =
            static_cast<size_t>(command) - static_cast<size_t>(Command::kSelectSpace1);
        if (index < strip.size()) SwitchSpace(strip[index]);
      } else if (command >= Command::kSelectTab1) {
        model_.SelectIndex(static_cast<size_t>(command) -
                           static_cast<size_t>(Command::kSelectTab1));
      }
  }
}

void BrowserWindow::OnInput(const std::wstring& text) {
  auto url = ResolveInput(text, settings_.Engine().prefix);
  if (!url) return;
  if (InternalPageOf(*url) != InternalPage::kNone) {
    // In a tab of its own: the one in front may have something to lose.
    OpenInternal(url->c_str());
    return;
  }
  host_.Navigate(model_.active_id(), std::move(*url));
  window_.HideField();
}

void BrowserWindow::OnCloseAsked() {
  if (!running_) return;
  if (closing_) {
    if (window_.asking()) OnClosing();  // the second time it does not ask
    return;
  }
  closing_ = true;
  host_.AskUnsaved([this](std::vector<TabId> unsaved) {
    if (unsaved.empty()) {
      OnClosing();
      return;
    }
    if (std::ranges::find(unsaved, model_.active_id()) == unsaved.end()) {
      ShowTab(unsaved.front());
    }
    Question question;
    question.title = app_.IsLast(this) ? L"Close Sill?" : L"Close this window?";
    question.text =
        unsaved.size() == 1
            ? std::wstring(L"What you changed on this page may not be saved.")
            : std::to_wstring(unsaved.size()) + L" pages may have something that is not saved.";
    question.buttons = {L"Close", L"Stay"};
    window_.Ask(std::move(question), [this](const std::optional<Answer>& answer) {
      closing_ = false;
      if (answer && answer->button == 0) OnClosing();
    });
  });
}

void BrowserWindow::OnClosing() {
  if (!running_) return;
  SaveSession();
  running_ = false;
  KillTimer(window_.hwnd(), kMaintainTimer);
  instance_.Unmark(window_.hwnd());
  // A menu, move or resize in progress is a loop of its own that would keep the process alive.
  SendMessageW(window_.hwnd(), WM_CANCELMODE, 0, 0);
  window_.End();
  window_.HidePopover();
  window_.HideMenu();
  window_.HideDialog();
  window_.ClearNotices();
  ShowWindow(window_.hwnd(), SW_HIDE);
  // While messages still run: their views are closed here, not with the window.
  window_.HideExtensionViews();
  if (!copied_.empty()) window_.ForgetSecret(copied_);
  if (std::exchange(has_private_, false)) {
    downloads_.RemovePrivate();
    host_.ForgetPrivate();
  }
  host_.CloseAll();
  // Read again by the window that opens them next.
  std::erase_if(sessions_, [this](const auto& one) { return HasSpace(one.first); });
  window_.Release();
  app_.OnWindowClosed(this);
}

void BrowserWindow::OnLowMemory() { host_.Maintain(true); }

bool BrowserWindow::OnTimer(UINT_PTR timer) {
  switch (timer) {
    case kSaveTimer:
      SaveSession();
      return true;
    case kMaintainTimer:
      host_.Maintain(false);
      if (host_.live_count() < 2) {
        KillTimer(window_.hwnd(), kMaintainTimer);
        maintaining_ = false;
      }
      return true;
    default:
      return false;
  }
}

bool BrowserWindow::OnMessage(UINT message, WPARAM wparam, LRESULT* result) {
  if (message == WM_TIMER) return OnTimer(wparam);
  return options_.test_hooks && OnTestMessage(message, wparam, result);
}

bool BrowserWindow::OnTestMessage(UINT message, WPARAM wparam, LRESULT* result) {
  if (message == kTestLowMemory) {
    host_.Maintain(true);
    return true;
  }
  if (message != kTestQuery) return false;
  switch (wparam) {
    case kTabs:
      *result = static_cast<LRESULT>(model_.tabs().size());
      break;
    case kLive:
      *result = static_cast<LRESULT>(host_.live_count());
      break;
    case kSuspended:
      *result = static_cast<LRESULT>(host_.suspended_count());
      break;
    case kActiveIndex:
      *result = static_cast<LRESULT>(model_.active_index());
      break;
    case kCommitMb:
      *result = static_cast<LRESULT>(host_.CommitMb());
      break;
    case kRulesInstalled:
      *result = host_.rules_installed();
      break;
    case kPopoverVisible:
      *result = window_.popover_visible();
      break;
    case kFound:
      *result = window_.found();
      break;
    case kTools:
      *result = host_.tools_visible();
      break;
    case kMenu:
      *result = window_.menu_visible();
      break;
    case kDialog:
      *result = window_.dialog_visible();
      break;
    case kLink:
      *result = window_.link_visible();
      break;
    case kZoomSign:
      *result = window_.zoom_visible();
      break;
    case kNotices:
      *result = static_cast<LRESULT>(window_.notice_count());
      break;
    case kValues:
      *result = window_.values_visible();
      break;
    case kSpace:
      *result = static_cast<LRESULT>(model_.space());
      break;
    case kExtension:
      *result = window_.extension_visible();
      break;
    case kFrames:
      *result = static_cast<LRESULT>(FrameClock::frames());
      break;
    case kToolsStage:
      *result = host_.tools_stage();
      break;
    case kBlocked:
      *result = host_.BlockedOn(model_.active_id());
      break;
    case kSidePanel:
      *result = window_.side_panel_visible();
      break;
    case kToggleSidePanel:
      if (const Tab* tab = model_.Find(model_.active_id())) {
        window_.ShowSidePanel(OriginOf(tab->url) + L"/side-panel");
      }
      *result = 1;
      break;
    case kAddLocalExtension:
    case kClickExtension:
    case kRunShortcut: {
      const std::vector<ExtensionInfo>& all = host_.extensions().Of(host_.ActiveStore());
      if (options_.data_dir == DefaultDataDir() || all.empty()) break;
      const ExtensionInfo info = all.front();
      if (wparam == kAddLocalExtension) {
        host_.extensions().Install(host_.ActiveStore(), info, [](const std::wstring&) {});
      } else if (wparam == kClickExtension) {
        OpenExtension(info);
      } else {
        for (const ExtensionCommand& command : info.manifest.commands) {
          if (command.name == kActionCommand) continue;
          RunExtensionCommand(info, command.name);
          break;
        }
      }
      *result = 1;
      break;
    }
    case kPageButton:
      *result = window_.page_button_visible();
      break;
    case kFieldVisible:
      *result = window_.field_visible();
      break;
    case kStatus:
      *result = static_cast<LRESULT>(host_.ActiveStatus());
      break;
    default:
      return false;
  }
  return true;
}

}  // namespace sill
