#include "engine/tab_host.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "core/internal_pages.h"
#include "core/url_input.h"
#include "core/utf.h"
#include "platform/audio_label.h"
#include "platform/file.h"

namespace sill {
namespace {

// A page that has not answered the probe by now is hung; it counts as a refusal.
constexpr int kLabelAttempts = 6;
constexpr UINT kLabelDelayMs = 400;
constexpr uint64_t kProbeTimeoutMs = 10'000;
constexpr UINT kWarmMs = 30'000;       // an engine warmed for nothing goes away after this
constexpr UINT kVisitDelayMs = 1'000;  // a page has its title by then, or was only passed through
constexpr uint64_t kTimerSlackMs = 500;

// A window that a page asked for. The page waits until it is told, so it is told in every case:
// also when the tab is closed before its page exists.
class WindowRequest {
 public:
  WindowRequest(std::function<void(std::function<void()>)> post,
                ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args,
                ComPtr<ICoreWebView2Deferral> deferral)
      : post_(std::move(post)), args_(std::move(args)), deferral_(std::move(deferral)) {}
  WindowRequest(const WindowRequest&) = delete;
  WindowRequest& operator=(const WindowRequest&) = delete;
  ~WindowRequest() {
    // Later: this may be let go inside the engine's own call.
    if (!given_) post_([args = args_, deferral = deferral_] { Answer(args, deferral); });
  }

  void Give(ICoreWebView2* window) {
    given_ = true;
    args_->put_NewWindow(window);
    Answer(args_, deferral_);
  }

 private:
  static void Answer(const ComPtr<ICoreWebView2NewWindowRequestedEventArgs>& args,
                     const ComPtr<ICoreWebView2Deferral>& deferral) {
    args->put_Handled(TRUE);
    deferral->Complete();
  }

  bool given_ = false;
  std::function<void(std::function<void()>)> post_;
  ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args_;
  ComPtr<ICoreWebView2Deferral> deferral_;
};

}  // namespace

TabHost::TabHost(TabModel& model, UiThread& ui_thread, Config config)
    : model_(model),
      ui_thread_(ui_thread),
      limits_(config.limits),
      clock_(std::move(config.clock)),
      on_visit_(std::move(config.on_visit)),
      on_download_(std::move(config.on_download)),
      on_engine_gone_(std::move(config.on_engine_gone)),
      environment_(config.user_data_dir, !config.filter_lists.empty()),
      blocker_(ui_thread,
               {.dir = std::move(config.blocker_dir),
                .marker_path = config.user_data_dir + L"\\sill-blocker.txt",
                .lists = std::move(config.filter_lists)},
               [this]() -> ICoreWebView2* {
                 for (const auto& [id, page] : pages_) {
                   if (page.view) return page.view->core();
                 }
                 return nullptr;
               }) {}

TabHost::~TabHost() { RemoveAllPages(); }

void TabHost::Navigate(TabId id, std::wstring url) {
  const InternalPage internal = InternalPageOf(url);
  if (internal != InternalPage::kNone) RemovePage(id);
  model_.SetTitle(id, TitleOf(internal));
  model_.SetScroll(id, 0);
  model_.SetUrl(id, url);
  if (internal != InternalPage::kNone) {
    if (delegate_) delegate_->OnHostPageChanged();
    return;
  }
  Page& page = pages_[id];
  page.restore_scroll = 0;
  if (page.view) {
    page.view->Navigate(url);
    ShowIfActive(id);
  } else {
    EnsureLive(id);
  }
}

void TabHost::Warm() {
  const TabId id = model_.active_id();
  const Tab* tab = model_.Find(id);
  if (!tab || !tab->IsBlank()) return;
  warm_until_ms_ = clock_() + kWarmMs;  // typing goes on
  if (!pages_.empty()) return;
  CoolDownLater(id);
  CreateView(id, [this, id](TabView& view) {
    const Tab* current = model_.Find(id);
    if (current && !current->IsBlank()) view.Navigate(current->url);
  });
}

void TabHost::CoolDownLater(TabId id) {
  ui_thread_.PostDelayed(kWarmMs, [this, alive = std::weak_ptr<int>(alive_), id] {
    if (alive.expired()) return;
    const Tab* tab = model_.Find(id);
    if (!tab || !tab->IsBlank() || !pages_.contains(id)) return;
    if (clock_() + kTimerSlackMs < warm_until_ms_) {
      CoolDownLater(id);
    } else {
      RemovePage(id);
    }
  });
}

void TabHost::ReloadStopped() {
  const auto it = pages_.find(model_.active_id());
  if (it == pages_.end() || !(it->second.stopped || it->second.failed)) return;
  RemovePage(it->first);
  EnsureLive(model_.active_id());
}

void TabHost::Reload() {
  if (ActiveStatus() == PageStatus::kBlank) return;
  if (TabView* view = ViewOf(model_.active_id())) {
    view->Reload();
  } else {
    ReloadStopped();
  }
}

void TabHost::Find(const std::wstring& text, bool forward) {
  if (TabView* view = ViewOf(model_.active_id())) {
    find_tab_ = model_.active_id();
    view->Find(text, forward);
  }
}

void TabHost::StopFind() {
  if (TabView* view = ViewOf(std::exchange(find_tab_, kNoTab))) view->StopFind();
}

void TabHost::OnViewFound(TabId id, int index, int count) {
  if (delegate_ && id == find_tab_) delegate_->OnHostFound(index, count);
}

void TabHost::OpenDevTools() {
  if (TabView* view = ViewOf(model_.active_id())) view->OpenDevTools();
}

void TabHost::GoBack() {
  if (TabView* view = ViewOf(model_.active_id())) view->GoBack();
}

void TabHost::GoForward() {
  if (TabView* view = ViewOf(model_.active_id())) view->GoForward();
}

bool TabHost::CanGoBack() const {
  const TabView* view = ViewOf(model_.active_id());
  return view && view->CanGoBack();
}

bool TabHost::CanGoForward() const {
  const TabView* view = ViewOf(model_.active_id());
  return view && view->CanGoForward();
}

void TabHost::CloseAll() {
  delegate_ = nullptr;
  RemoveAllPages();
}

void TabHost::ToggleBlocking() {
  const TabId id = model_.active_id();
  const Tab* tab = model_.Find(id);
  if (!tab || !ViewOf(id)) return;
  blocker_.ToggleSite(DisplayHost(tab->url), [this, id] {
    if (TabView* view = ViewOf(id)) view->Reload();
    if (delegate_) delegate_->OnHostPageChanged();
  });
}

std::vector<std::wstring> TabHost::AllowedSites() const {
  std::vector<std::wstring> sites;
  for (const std::string& site : blocker_.allowed_sites()) sites.push_back(FromUtf8(site));
  return sites;
}

void TabHost::BlockAgain(const std::wstring& site) {
  if (blocker_.IsSiteAllowed(site)) blocker_.ToggleSite(site, [] {});
}

bool TabHost::IsBlockingOff(std::wstring_view url) const {
  return blocker_.IsSiteAllowed(DisplayHost(url));
}

void TabHost::EnsureLive(TabId id) {
  const Tab* tab = model_.Find(id);
  if (!tab || tab->IsBlank() || InternalPageOf(tab->url) != InternalPage::kNone) return;
  Page& page = pages_[id];
  if (page.view || page.generation != 0) return;  // live, or on its way
  page.restore_scroll = tab->scroll_y;
  CreateView(id, [this, id](TabView& view) {
    // The URL is read now, so a navigation asked for while starting wins.
    if (const Tab* current = model_.Find(id)) view.Navigate(current->url);
  });
}

void TabHost::CreateView(TabId id, ViewReady ready) {
  Page& page = pages_[id];
  const uint32_t generation = next_generation_++;
  page.generation = generation;
  page.stopped = false;
  page.failed = false;
  const std::weak_ptr<int> alive = alive_;
  environment_.Get([this, alive, id, generation,
                    ready = std::move(ready)](ICoreWebView2Environment* environment) {
    if (alive.expired()) return;
    if (!environment) {
      FailPage(id, generation);
      return;
    }
    auto handler = SILL_CALLBACK(
        CreateCoreWebView2ControllerCompletedHandler,
        [this, alive, id, generation, ready](HRESULT result, ICoreWebView2Controller* controller) {
          if (alive.expired()) {
            if (controller) controller->Close();
          } else {
            OnControllerCreated(id, generation, SUCCEEDED(result) ? controller : nullptr, ready);
          }
        });
    if (FAILED(environment->CreateCoreWebView2Controller(parent_, handler.get()))) {
      FailPage(id, generation);
    }
  });
}

void TabHost::OnControllerCreated(TabId id, uint32_t generation,
                                  ICoreWebView2Controller* controller, const ViewReady& ready) {
  if (!controller) {
    FailPage(id, generation);
    return;
  }
  const auto it = pages_.find(id);
  if (it == pages_.end() || it->second.generation != generation) {
    // The tab was closed while its page was starting. Not inside the engine's own call.
    ui_thread_.Post(
        [unused = ComPtr<ICoreWebView2Controller>::Share(controller)] { unused->Close(); });
    return;
  }
  auto view = std::make_unique<TabView>(id, ComPtr<ICoreWebView2Controller>::Share(controller),
                                        this, background_);
  if (!view->valid()) {
    FailPage(id, generation);
    return;
  }
  it->second.view = std::move(view);
  ApplyScheme(it->second.view->core());
  blocker_.OnViewCreated();
  ready(*it->second.view);
  ShowIfActive(id);
  if (delegate_) delegate_->OnHostPageChanged();
}

void TabHost::FailPage(TabId id, uint32_t generation) {
  const auto it = pages_.find(id);
  if (it == pages_.end() || it->second.generation != generation) return;
  it->second.generation = 0;
  it->second.failed = true;
  if (delegate_) delegate_->OnHostPageChanged();
}

void TabHost::ShowIfActive(TabId id) {
  TabView* view = ViewOf(id);
  if (!view || id != model_.active_id() || !window_visible_) return;
  const Tab* tab = model_.Find(id);
  if (!tab || tab->IsBlank()) return;  // warmed, nothing to show yet
  view->Show(bounds_);
  if (corners_ > 0) ApplyCorners();
  const HWND focus = GetFocus();
  if (GetForegroundWindow() == parent_ && (focus == parent_ || !focus)) view->Focus();
}

void TabHost::SetBounds(const RECT& bounds) {
  bounds_ = bounds;
  if (TabView* view = ViewOf(model_.active_id())) view->SetBounds(bounds);
  if (corners_ > 0) ApplyCorners();
}

void TabHost::SetColorScheme(ThemeChoice choice) {
  if (scheme_ == choice) return;
  scheme_ = choice;
  for (const auto& [id, page] : pages_) {
    if (page.view) {
      ApplyScheme(page.view->core());  // it is of the profile, so one is enough
      return;
    }
  }
}

void TabHost::ApplyScheme(ICoreWebView2* view) const {
  const auto view13 = SILL_AS(ComPtr<ICoreWebView2>::Share(view), ICoreWebView2_13);
  ComPtr<ICoreWebView2Profile> profile;
  if (!view13 || FAILED(view13->get_Profile(profile.Out()))) return;
  profile->put_PreferredColorScheme(
      scheme_ == ThemeChoice::kLight  ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT
      : scheme_ == ThemeChoice::kDark ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                      : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO);
}

void TabHost::SetCorners(int radius) {
  if (corners_ == radius) return;
  corners_ = radius;
  ApplyCorners();
}

void TabHost::ApplyCorners() const {
  // The engine has no corners of its own: its windows are cut. Each is a child of the main window.
  if (!parent_) return;
  for (HWND child = GetWindow(parent_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
    wchar_t name[64];
    if (GetClassNameW(child, name, 64) == 0 ||
        !std::wstring_view(name).starts_with(L"Chrome_WidgetWin")) {
      continue;
    }
    HRGN region = nullptr;
    if (corners_ > 0) {
      const int width = static_cast<int>(bounds_.right - bounds_.left);
      const int height = static_cast<int>(bounds_.bottom - bounds_.top);
      region = CreateRoundRectRgn(0, 0, width + 1, height + 1, 2 * corners_, 2 * corners_);
    }
    SetWindowRgn(child, region, TRUE);  // owns the region from here on
  }
}

void TabHost::SetWindowVisible(bool visible) {
  if (window_visible_ == visible) return;
  window_visible_ = visible;
  ++hidden_turn_;
  if (visible) {
    ShowIfActive(model_.active_id());
    return;
  }
  if (TabView* view = ViewOf(model_.active_id())) view->Hide();
  SuspendWhileHidden(false);
}

void TabHost::SuspendWhileHidden(bool was_idle) {
  // Two quiet checks in a row: one may fall between two songs.
  // Maintain() spares the active page, which nothing else would stop while the window is minimized.
  ui_thread_.PostDelayed(static_cast<UINT>(limits_.suspend_after_ms / 2),
                         [this, alive = std::weak_ptr<int>(alive_), turn = hidden_turn_, was_idle] {
                           if (alive.expired() || turn != hidden_turn_) return;
                           TabView* view = ViewOf(model_.active_id());
                           if (!view || view->suspended()) return;
                           const bool idle = !view->IsBusy();
                           if (idle && was_idle) view->Suspend();
                           SuspendWhileHidden(idle);  // the engine may refuse
                         });
}

void TabHost::FocusPage() {
  TabView* view = ViewOf(model_.active_id());
  if (view && view->visible()) view->Focus();
}

void TabHost::NotifyMoved() {
  if (TabView* view = ViewOf(model_.active_id())) view->NotifyMoved();
}

void TabHost::OnActiveTabChanged(TabId previous, TabId current) {
  // Show the new page before hiding the old one, so the window never flashes.
  EnsureLive(current);
  ShowIfActive(current);
  if (previous != current) {
    if (TabView* view = ViewOf(previous)) view->Hide();
  }
}

void TabHost::OnTabClosing(TabId id) { RemovePage(id); }

void TabHost::OnViewTitle(TabId id, std::wstring title) {
  const Tab* tab = model_.Find(id);
  if (tab && !tab->IsBlank()) model_.SetTitle(id, std::move(title));
}

void TabHost::OnViewUrl(TabId id, std::wstring url) {
  // A page may not pass for one of Sill.
  if (!url.empty() && url != L"about:blank" && !IsInternalUrl(url))
    model_.SetUrl(id, std::move(url));
}

void TabHost::OnViewIcon(TabId id, const std::string& png) {
  const Tab* tab = model_.Find(id);
  if (delegate_ && tab) delegate_->OnHostIcon(tab->url, png);
}

bool TabHost::OnViewNavigating(TabId id, const std::wstring& url) {
  std::wstring target = blocker_.SkipTarget(url);
  if (target.empty()) return false;
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, target = std::move(target)] {
    if (alive.expired()) return;
    // By the page and not by Sill: a navigation of the browser would be trusted with the cookies
    // that a site keeps from others. SkipTo leaves nothing in the target that ends the string.
    if (TabView* view = ViewOf(id)) view->Run(L"location.href=\"" + target + L"\"");
  });
  return true;
}

std::wstring TabHost::OnViewScript(const std::wstring& url) {
  return url.starts_with(L"http") ? blocker_.PageScript(Host(url)) : std::wstring();
}

void TabHost::OnViewLoading(TabId id) {
  if (delegate_) delegate_->OnHostLoading(id, true);
}

void TabHost::OnViewSound() { LabelSound(kLabelAttempts); }

void TabHost::LabelSound(int attempts) {
  // The sound starts a moment after the page says so.
  if (attempts == 0) return;
  ui_thread_.PostDelayed(kLabelDelayMs, [this, alive = std::weak_ptr<int>(alive_), attempts] {
    if (alive.expired()) return;
    const std::vector<DWORD> ids = environment_.ProcessIds();
    if (!LabelAudioSessions(ids, L"Sill", ExecutablePath())) LabelSound(attempts - 1);
  });
}

void TabHost::OnViewHistory(TabId id) {
  if (delegate_ && id == model_.active_id()) delegate_->OnHostPageChanged();
}

void TabHost::OnViewContent(TabId id, std::wstring url) {
  if (id == find_tab_) {
    // What was found is gone with the page.
    if (TabView* view = ViewOf(id)) view->StopFind();
    if (delegate_) delegate_->OnHostFound(0, 0);
  }
  TabView* view = ViewOf(id);
  if (!view || !url.starts_with(L"http")) return;
  const std::wstring script = blocker_.HideScript(Host(url));
  if (!script.empty()) view->Run(script);
}

void TabHost::OnViewMoved(TabId id) { NoteVisit(id); }

void TabHost::OnViewDownload(ICoreWebView2DownloadStartingEventArgs* args) {
  if (on_download_) on_download_(args);
}

void TabHost::NoteVisit(TabId id) {
  const Tab* noted = model_.Find(id);
  if (!on_visit_ || !noted) return;
  ui_thread_.PostDelayed(
      kVisitDelayMs, [this, alive = std::weak_ptr<int>(alive_), id, url = noted->url] {
        if (alive.expired()) return;
        const auto it = pages_.find(id);
        const Tab* tab = model_.Find(id);
        if (it == pages_.end() || !tab || tab->url != url || it->second.visited == url) return;
        it->second.visited = tab->url;
        on_visit_(tab->url, tab->title);
      });
}

bool TabHost::ClearBrowsingData() {
  for (const auto& [id, page] : pages_) {
    if (!page.view) continue;
    const auto view13 = SILL_AS(ComPtr<ICoreWebView2>::Share(page.view->core()), ICoreWebView2_13);
    ComPtr<ICoreWebView2Profile> profile;
    if (!view13 || FAILED(view13->get_Profile(profile.Out()))) return false;
    const auto profile2 = SILL_AS(profile, ICoreWebView2Profile2);
    return profile2 && SUCCEEDED(profile2->ClearBrowsingDataAll(nullptr));
  }
  return false;
}

void TabHost::OnViewLoaded(TabId id, bool ok) {
  if (ok) NoteVisit(id);
  if (delegate_) delegate_->OnHostLoading(id, false);
  const auto it = pages_.find(id);
  if (it == pages_.end() || !it->second.view) return;
  const double y = std::exchange(it->second.restore_scroll, 0);
  if (y > 0) it->second.view->ScrollTo(y);
}

void TabHost::OnViewNewWindow(TabId opener, ICoreWebView2NewWindowRequestedEventArgs* args) {
  BOOL user_initiated = FALSE;
  args->get_IsUserInitiated(&user_initiated);
  if (!user_initiated) {
    args->put_Handled(TRUE);  // unrequested popup
    return;
  }
  CoString uri;
  args->get_Uri(uri.Out());
  const Tab* from = model_.Find(opener);
  if (IsInternalUrl(uri.c_str()) ||
      (from && blocker_.IsPopupBlocked(Host(from->url), Host(uri.c_str())))) {
    args->put_Handled(TRUE);
    return;
  }
  ComPtr<ICoreWebView2WindowFeatures> features;
  BOOL sized = FALSE;
  if (SUCCEEDED(args->get_WindowFeatures(features.Out()))) features->get_HasSize(&sized);
  // The engine does not say how a link was clicked. A popup with a size is always wanted in front.
  const bool middle = GetAsyncKeyState(VK_MBUTTON) != 0;  // down now or pressed since last asked
  const bool background = !sized && (middle || GetAsyncKeyState(VK_CONTROL) < 0);
  ComPtr<ICoreWebView2Deferral> deferral;
  if (FAILED(args->GetDeferral(deferral.Out()))) return;
  std::wstring url = uri.c_str();
  if (url.empty()) url = L"about:blank";
  // The new page must be handed to the opener, otherwise sign-in popups lose window.opener.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), url = std::move(url), background,
                   request = std::make_shared<WindowRequest>(
                       ui_thread_.Poster(),
                       ComPtr<ICoreWebView2NewWindowRequestedEventArgs>::Share(args), deferral)] {
    if (alive.expired()) return;
    const TabId id = model_.Add({}, false, link_last_);
    // Taken out when given, so that the page is told at once and not when the function goes.
    auto waiting = std::make_shared<std::shared_ptr<WindowRequest>>(request);
    CreateView(id, [waiting](TabView& view) {
      (*waiting)->Give(view.core());
      waiting->reset();
    });
    model_.SetUrl(id, url);
    if (!background) model_.Select(id);
  });
}

void TabHost::OnViewCloseRequested(TabId id) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
    if (!alive.expired()) model_.Close(id);
  });
}

void TabHost::OnViewProcessGone(TabId id, bool whole_browser) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, whole_browser] {
    if (alive.expired()) return;
    const TabId active = model_.active_id();
    if (whole_browser) {
      RemoveAllPages();
      environment_.Reset();
      blocker_.OnEngineGone();
      if (on_engine_gone_) on_engine_gone_();
      pages_[active].stopped = true;
    } else if (RemovePage(id) && id == active) {
      pages_[active].stopped = true;
    }
    if (delegate_) {
      if (id == active || whole_browser) delegate_->OnHostFullscreen(false);
      delegate_->OnHostPageChanged();
    }
  });
}

void TabHost::OnViewFullscreen(TabId id, bool on) {
  if (delegate_ && id == model_.active_id()) delegate_->OnHostFullscreen(on);
}

bool TabHost::OnViewKey(UINT virtual_key, bool repeated) {
  return delegate_ && delegate_->OnHostKey(virtual_key, repeated);
}

void TabHost::Maintain(bool low_memory) {
  if (live_count() < 2 && !low_memory) return;
  const uint64_t now = clock_();
  std::vector<PageState> states;
  for (auto& [id, page] : pages_) {
    const Tab* tab = model_.Find(id);
    if (!page.view || !tab) continue;
    if (page.probe_started_ms != 0) {
      if (now - page.probe_started_ms < kProbeTimeoutMs) return;  // one at a time
      page.probe_started_ms = 0;
      page.refused_last_used_ms = tab->last_used_ms;
    }
    PageState state;
    state.id = id;
    state.last_used_ms = tab->last_used_ms;
    state.visible = id == model_.active_id();
    state.suspended = page.view->suspended();
    const bool refused = page.refused_last_used_ms == tab->last_used_ms;
    state.busy = !state.visible && (refused || page.view->IsBusy());
    states.push_back(state);
  }
  const DiscardDecision decision =
      DecideDiscard(states, limits_, environment_.CommitMb(), low_memory, now);
  for (const TabId id : decision.suspend) {
    if (TabView* view = ViewOf(id)) view->Suspend();
  }
  if (decision.discard) StartDiscard(*decision.discard);
}

void TabHost::StartDiscard(TabId id) {
  const auto it = pages_.find(id);
  if (it == pages_.end() || !it->second.view) return;
  it->second.probe_started_ms = clock_();
  it->second.view->Probe([this, id](ProbeResult result) {
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, result] {
      if (!alive.expired()) FinishDiscard(id, result);
    });
  });
}

void TabHost::FinishDiscard(TabId id, ProbeResult result) {
  const auto it = pages_.find(id);
  if (it == pages_.end() || !it->second.view) return;
  it->second.probe_started_ms = 0;
  // The user may have come back, or the page may have become busy, while it was asked.
  if (id == model_.active_id() || it->second.view->IsBusy()) return;
  if (!result.safe) {
    // Not asked again until the user has been back, so it cannot starve the other pages.
    const Tab* tab = model_.Find(id);
    it->second.refused_last_used_ms = tab ? tab->last_used_ms : 0;
    return;
  }
  model_.SetScroll(id, result.scroll_y);
  RemovePage(it->first);
}

PageStatus TabHost::ActiveStatus() const {
  const Tab* tab = model_.Find(model_.active_id());
  if (!tab || tab->IsBlank()) return PageStatus::kBlank;
  if (InternalPageOf(tab->url) != InternalPage::kNone) return PageStatus::kInternal;
  const auto it = pages_.find(tab->id);
  if (it == pages_.end()) return PageStatus::kStarting;
  if (it->second.view) return PageStatus::kLive;
  if (it->second.stopped) return PageStatus::kStopped;
  return it->second.failed ? PageStatus::kEngineMissing : PageStatus::kStarting;
}

size_t TabHost::live_count() const {
  return static_cast<size_t>(std::ranges::count_if(
      pages_, [](const auto& entry) { return entry.second.view != nullptr; }));
}

size_t TabHost::suspended_count() const {
  return static_cast<size_t>(std::ranges::count_if(pages_, [](const auto& entry) {
    return entry.second.view && entry.second.view->suspended();
  }));
}

TabView* TabHost::ViewOf(TabId id) const {
  const auto it = pages_.find(id);
  return it == pages_.end() ? nullptr : it->second.view.get();
}

bool TabHost::RemovePage(TabId id) { return !pages_.extract(id).empty(); }

void TabHost::RemoveAllPages() { const std::map<TabId, Page> closing = std::exchange(pages_, {}); }

}  // namespace sill
