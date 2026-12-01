#include "app/application.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "core/session_codec.h"
#include "core/url_input.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

enum Timer : UINT_PTR { kSaveTimer = 1, kMaintainTimer, kRearmLowMemoryTimer };
constexpr UINT kSaveDelayMs = 1'500;
constexpr UINT kMaintainPeriodMs = 15'000;
constexpr UINT kRearmLowMemoryMs = 5'000;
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
  kValues
};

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

Application::Application(Options options)
    : options_(std::move(options)),
      settings_path_(options_.data_dir + L"\\settings.txt"),
      settings_(DecodeSettings(ReadWholeFile(settings_path_).value_or(""))),
      session_path_(options_.data_dir + L"\\session.txt"),
      instance_(options_.data_dir),
      downloads_(ui_thread_, options_.data_dir + L"\\downloads.txt"),
      pages_(settings_, downloads_, options_.data_dir + L"\\history.txt",
             options_.data_dir + L"\\bookmarks.txt"),
      model_(Now),
      host_(model_, ui_thread_, HostConfig()),
      window_(model_, host_, options_.data_dir + L"\\Icons") {}

TabHost::Config Application::HostConfig() {
  TabHost::Config config;
  config.user_data_dir = options_.data_dir + L"\\WebView2";
  config.blocker_dir = options_.data_dir + L"\\Blocker";
  config.limits = LimitsFrom(options_, settings_);
  config.clock = Now;
  config.on_visit = [this](const std::wstring& url, const std::wstring& title) {
    pages_.Record(url, title);
  };
  config.on_download = [this](ICoreWebView2DownloadStartingEventArgs* args) {
    downloads_.OnStarting(args);
  };
  config.on_engine_gone = [this] { downloads_.OnEngineGone(); };
  const std::wstring zoom_path = options_.data_dir + L"\\zoom.txt";
  config.zoom = SiteZoom::Decode(ReadWholeFile(zoom_path).value_or(""));
  config.on_zoom = [zoom_path](const SiteZoom& zoom) { WriteFileAtomic(zoom_path, zoom.Encode()); };
  if (!options_.filter_lists.empty()) {
    config.filter_lists = options_.filter_lists;
  } else if (options_.blocking && settings_.blocking) {
    config.filter_lists = {L"https://easylist.to/easylist/easylist.txt",
                           L"https://easylist.to/easylist/easyprivacy.txt",
                           L"https://pgl.yoyo.org/adservers/"
                           L"serverlist.php?hostformat=adblockplus&showintro=0&mimetype=plaintext",
                           L"https://ublockorigin.github.io/uAssets/filters/filters.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/badware.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/privacy.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/quick-fixes.min.txt",
                           L"https://ublockorigin.github.io/uAssets/filters/unbreak.min.txt"};
  }
  return config;
}

int Application::Run(HINSTANCE instance, int show_command) {
  const std::wstring url =
      options_.url.empty() ? std::wstring()
                           : ResolveInput(options_.url, settings_.Engine().prefix).value_or(L"");
  if (!instance_.Acquire()) {
    instance_.ForwardToOwner(url);
    return 0;
  }
  if (!EnsureDirectory(options_.data_dir) || !ui_thread_.Create(instance)) return 1;

  MainWindow::Callbacks callbacks;
  callbacks.on_command = [this](Command command) { OnCommand(command); };
  callbacks.on_input = [this](const std::wstring& text) { OnInput(text); };
  callbacks.on_remote_url = [this](std::wstring remote) { model_.Add(std::move(remote), true); };
  callbacks.on_closing = [this] { OnCloseAsked(); };
  callbacks.on_ending = [this] { OnClosing(); };
  callbacks.on_page_shown = [this] { OnPageShown(); };
  callbacks.panel.on_action = [this](size_t row, int action) { pages_.OnAction(row, action); };
  callbacks.on_suggest = [this](const std::wstring& text) { return pages_.Suggest(text); };
  callbacks.bookmarks = [this]() -> const std::vector<Visit>& { return pages_.bookmarks(); };
  callbacks.on_bookmark = [this](const std::wstring& address, bool background) {
    OpenBookmark(address, background);
  };
  callbacks.on_bookmark_moved = [this](size_t from, size_t to) { pages_.MoveBookmark(from, to); };
  callbacks.on_bookmark_removed = [this](const std::wstring& address) {
    pages_.RemoveBookmark(address);
  };
  callbacks.on_popover = [this](Popover::Part part, size_t index) { OnPopover(part, index); };
  callbacks.on_outside = [this](const std::wstring& uri) { OpenOutside(window_.hwnd(), uri); };
  callbacks.on_permissions = [this] { pages_.OnPermissionsChanged(); };
  callbacks.on_field_closed = [this] { pages_.ForgetSuggestions(); };
  callbacks.panel.on_query = [this](const std::wstring& query) { pages_.OnQuery(query); };
  callbacks.on_message = [this](UINT message, WPARAM wparam, LPARAM, LRESULT* result) {
    return OnMessage(message, wparam, result);
  };
  window_.SetAppearance(settings_.look);
  if (!window_.Create(instance, std::move(callbacks))) return 1;
  instance_.Mark(window_.hwnd());
  window_.SetNoticesAlways(options_.test_hooks);
  Pages::Callbacks pages;
  pages.show = [this](PanelPage page, bool fresh) { window_.ShowPanel(std::move(page), fresh); };
  pages.open = [this](const std::wstring& address) { model_.Add(address, true); };
  pages.open_bookmark = [this](const std::wstring& address) { OpenBookmark(address, false); };
  pages.settings_changed = [this] { ApplySettings(); };
  pages.bookmarks_changed = [this] {
    window_.OnBookmarksChanged();
    if (window_.popover_visible() && pages_.popover_page() == InternalPage::kBookmarks) {
      window_.UpdatePopover(pages_.MakePopover(InternalPage::kBookmarks));
    }
  };
  pages.clear_browsing_data = [this] { return host_.ClearBrowsingData(); };
  pages.allowed_sites = [this] { return host_.AllowedSites(); };
  pages.block_again = [this](const std::wstring& site) { host_.BlockAgain(site); };
  pages.permissions = [this] { return host_.permissions(); };
  pages.refresh_permissions = [this] { host_.RefreshPermissions(); };
  pages.forget_permission = [this](const SitePermission& one) { host_.ForgetPermission(one); };
  pages.window = [this] { return window_.hwnd(); };
  pages_.SetCallbacks(std::move(pages));
  downloads_.Attach(window_.hwnd());
  downloads_.SetChanged([this] {
    window_.SetDownloading(downloads_.list().ActiveProgress());
    pages_.OnDownloadsChanged();
    if (window_.popover_visible() && pages_.popover_page() == InternalPage::kDownloads) {
      window_.UpdatePopover(pages_.MakePopover(InternalPage::kDownloads));
    }
  });
  downloads_.SetStarted([this] {
    // So that it is seen to start, wherever the user is. Not inside the engine's call.
    ui_thread_.Post([this] {
      if (!running_ || shown_page_ == InternalPage::kDownloads) return;
      if (window_.popover_visible()) return;
      window_.ShowPopover(InternalPage::kDownloads, pages_.MakePopover(InternalPage::kDownloads),
                          true);
    });
  });
  downloads_.Configure(settings_.download_dir, settings_.ask_where);
  host_.SetStrict(settings_.strict);
  host_.SetColorScheme(settings_.look.theme);
  host_.SetLinkLast(settings_.link_last);
  model_.SetCloseToLast(settings_.close_to_last);
  pages_.TidyHistoryFile();

  // The host reacts first, so the window draws what the engine is already doing.
  model_.AddObserver(&host_);
  model_.AddObserver(&window_);
  model_.AddObserver(this);
  window_.Show(show_command);
  RestoreSession();
  if (!url.empty()) OnInput(url);
  running_ = true;
  ui_thread_.SetLowMemoryCallback([this] { OnLowMemory(); });
  ui_thread_.ArmLowMemory();

  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    // Shortcuts work wherever the focus is inside Sill's own windows.
    if (message.message == WM_KEYDOWN &&
        window_.HandleKey(static_cast<UINT>(message.wParam),
                          (HIWORD(message.lParam) & KF_REPEAT) != 0)) {
      continue;
    }
    TranslateMessage(&message);
    window_.SetDispatching(true);
    DispatchMessageW(&message);
    window_.SetDispatching(false);
  }
  return static_cast<int>(message.wParam);
}

void Application::RestoreSession() {
  auto session = LoadSession(session_path_);
  if (!session) {
    // Keep what could not be read: the next save must not destroy it.
    CopyFileW(session_path_.c_str(), (session_path_ + L".unreadable").c_str(), FALSE);
    session = LoadSession(session_path_ + L".bak");
  }
  if (!session || !settings_.restore_session) session.emplace();
  model_.Restore(std::move(session->tabs), session->active);
}

void Application::ApplySettings() {
  WriteFileAtomic(settings_path_, EncodeSettings(settings_));
  host_.SetLimits(LimitsFrom(options_, settings_));
  host_.SetStrict(settings_.strict);
  host_.SetColorScheme(settings_.look.theme);
  host_.SetLinkLast(settings_.link_last);
  model_.SetCloseToLast(settings_.close_to_last);
  downloads_.Configure(settings_.download_dir, settings_.ask_where);
  window_.SetAppearance(settings_.look);
}

void Application::OnPageShown() {
  const Tab* tab = model_.Find(model_.active_id());
  const InternalPage page = tab ? InternalPageOf(tab->url) : InternalPage::kNone;
  const TabId id = page == InternalPage::kNone ? kNoTab : model_.active_id();
  if (page == shown_page_ && id == shown_tab_) return;
  shown_page_ = page;
  shown_tab_ = id;
  if (page == InternalPage::kNone) window_.HidePanel();
  pages_.Show(page);
}

void Application::OpenInternal(const wchar_t* url) {
  for (const Tab& tab : model_.tabs()) {
    if (tab.url == url) {
      model_.Select(tab.id);
      return;
    }
  }
  const Tab* active = model_.Find(model_.active_id());
  const TabId id = active && active->IsBlank() ? active->id : model_.Add({}, true);
  host_.Navigate(id, url);
  window_.HideField();
}

void Application::ShowPopover(InternalPage page) {
  const bool same = pages_.popover_page() == page;
  if (same && window_.popover_visible() && !window_.popover_brief()) {
    window_.HidePopover();  // asked for twice: the whole list
    OnPopover(Popover::Part::kAll, 0);
    return;
  }
  if (same && window_.popover_just_hidden()) return;  // by this very click
  window_.ShowPopover(page, pages_.MakePopover(page), false);
}

void Application::OnPopover(Popover::Part part, size_t index) {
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

void Application::OpenBookmark(std::wstring url, bool background) {
  if (!background) {
    for (const Tab& tab : model_.tabs()) {
      if (tab.url == url) {
        model_.Select(tab.id);
        return;
      }
    }
    const Tab* active = model_.Find(model_.active_id());
    if (active && active->IsBlank()) {
      host_.Navigate(active->id, std::move(url));
      window_.HideField();
      return;
    }
  }
  model_.Add(std::move(url), !background, true);
}

void Application::SaveSession() {
  if (save_pending_) KillTimer(window_.hwnd(), kSaveTimer);
  save_pending_ = false;
  WriteFileAtomic(session_path_, EncodeSession(model_.tabs(), model_.active_index()));
}

void Application::OnTabsChanged() {
  if (!running_) return;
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

void Application::OnCommand(Command command) {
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
      if (command >= Command::kSelectTab1) {
        model_.SelectIndex(static_cast<size_t>(command) -
                           static_cast<size_t>(Command::kSelectTab1));
      }
  }
}

void Application::OnInput(const std::wstring& text) {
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

void Application::OnCloseAsked() {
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
      model_.Select(unsaved.front());
    }
    Question question;
    question.title = L"Close Sill?";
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

void Application::OnClosing() {
  if (!running_) return;
  running_ = false;
  SaveSession();
  // A menu, move or resize in progress is a loop of its own that would keep the process alive.
  SendMessageW(window_.hwnd(), WM_CANCELMODE, 0, 0);
  window_.HidePopover();
  window_.HideMenu();
  window_.HideDialog();
  window_.ClearNotices();
  ShowWindow(window_.hwnd(), SW_HIDE);
  host_.CloseAll();
  PostQuitMessage(0);
}

void Application::OnLowMemory() {
  host_.Maintain(true);
  SetTimer(window_.hwnd(), kRearmLowMemoryTimer, kRearmLowMemoryMs, nullptr);
}

bool Application::OnTimer(UINT_PTR timer) {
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
    case kRearmLowMemoryTimer:
      KillTimer(window_.hwnd(), kRearmLowMemoryTimer);
      ui_thread_.ArmLowMemory();
      return true;
    default:
      return false;
  }
}

bool Application::OnMessage(UINT message, WPARAM wparam, LRESULT* result) {
  if (message == WM_TIMER) return OnTimer(wparam);
  return options_.test_hooks && OnTestMessage(message, wparam, result);
}

bool Application::OnTestMessage(UINT message, WPARAM wparam, LRESULT* result) {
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
