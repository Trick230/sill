#include "engine/tab_host.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "core/internal_pages.h"
#include "core/json_text.h"
#include "core/url_input.h"
#include "core/utf.h"
#include "engine/webview2_engine_store.h"
#include "engine/webview2_extension_view.h"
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
constexpr int kToolsGap = 8;      // pixels
constexpr UINT kCloseMs = 600;    // that a page has to answer whether it may be closed
constexpr UINT kUnsavedMs = 500;  // that pages have to answer before the window is closed
constexpr size_t kMaxQuestions = 20;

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

TabHost::TabHost(TabModel& model, UiThread& ui_thread, Engine& engine, Config config)
    : model_(model),
      ui_thread_(ui_thread),
      engine_(engine),
      environment_(engine.environment()),
      blocker_(engine.blocker()),
      extensions_(engine.extensions()),
      permissions_(engine.permissions()),
      certificates_(engine.certificates()),
      zoom_(engine.zoom()),
      limits_(config.limits),
      clock_(std::move(config.clock)),
      on_visit_(std::move(config.on_visit)),
      store_of_(std::move(config.store_of)),
      on_download_(std::move(config.on_download)),
      on_engine_gone_(std::move(config.on_engine_gone)),
      on_login_(std::move(config.on_login)),
      knows_logins_(std::move(config.knows_logins)),
      extension_events_(
          ui_thread, [this](ExtensionView::Events events,
                            std::function<void(std::unique_ptr<ExtensionView>)> made) {
            return parent_ && MakeExtensionView(parent_, std::move(events), std::move(made));
          }) {
  engine_.Add(this);
}

TabHost::~TabHost() {
  RemoveAllPages();
  engine_.Remove(this);
}

StoreHandle TabHost::StoreIn(const std::wstring& store) const {
  for (const auto& [id, page] : pages_) {
    if (!page.view || page.store != store) continue;
    if (StoreHandle handle = StoreOfView(page.view->core())) return handle;
  }
  return nullptr;
}

void TabHost::OnScriptsChanged() {
  for (const auto& [id, page] : pages_) {
    if (page.view) page.view->RefreshScript();
  }
}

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

int TabHost::tools_stage() const {
  if (!tools_shown_) return 0;
  if (!tools_) return 1;
  return tools_->ready() ? 3 : 2;
}

void TabHost::ToggleDevTools() {
  const TabId id = model_.active_id();
  if (tools_tab_ == id) {
    CloseDevTools();
    FocusPage();
  } else if (ActiveStatus() == PageStatus::kLive) {
    OpenDevTools(id, std::nullopt);
  }
}

void TabHost::OnViewMenu(TabId id, std::vector<MenuItem> items, POINT point,
                         std::function<void(std::optional<int>)> done) {
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, items = std::move(items), point,
                   done = std::move(done)]() mutable {
    if (alive.expired() || !delegate_ || id != model_.active_id()) {
      done(std::nullopt);
      return;
    }
    const RECT page = PageBounds();
    if (TabView* view = ViewOf(id)) view->pickers().KeepKeys(true);
    delegate_->OnHostMenu(std::move(items), {page.left + point.x, page.top + point.y},
                          [this, alive, id, done = std::move(done)](std::optional<int> chosen) {
                            TabView* view = alive.expired() ? nullptr : ViewOf(id);
                            if (view) view->pickers().KeepKeys(false);
                            done(chosen);
                          });
  });
}

void TabHost::OnViewInspect(TabId id, POINT point) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, point] {
    if (alive.expired() || id != model_.active_id()) return;
    if (tools_tab_ == id && tools_) {
      tools_->Inspect(point);
      tools_->Focus();
    } else {
      OpenDevTools(id, point);
    }
  });
}

void TabHost::OpenDevTools(TabId id, std::optional<POINT> inspect) {
  if (!ViewOf(id) || !parent_) return;
  CloseDevTools();
  tools_window_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0,
                                  parent_, nullptr, nullptr, nullptr);
  if (!tools_window_) return;
  tools_tab_ = id;
  tools_inspect_ = inspect;
  tools_turn_ = std::make_shared<int>(0);
  LayoutTools();
  environment_.Get([this, alive = std::weak_ptr<int>(alive_),
                    turn = std::weak_ptr<int>(tools_turn_)](ICoreWebView2Environment* environment) {
    if (alive.expired() || turn.expired()) return;
    if (!environment) {
      CloseDevTools();
      return;
    }
    const HRESULT result = environment->CreateCoreWebView2Controller(
        tools_window_,
        SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                      [this, alive, turn, focus_at_start = GetFocus()](
                          HRESULT status, ICoreWebView2Controller* controller) {
                        if (alive.expired() || turn.expired()) {
                          if (controller) controller->Close();
                          return;
                        }
                        TabView* view = ViewOf(tools_tab_);
                        if (FAILED(status) || !controller || !view) {
                          if (controller) controller->Close();
                          // Not inside the engine's own call.
                          ui_thread_.Post([this, alive, turn] {
                            if (!alive.expired() && !turn.expired()) CloseDevTools();
                          });
                          return;
                        }
                        DevTools::Callbacks callbacks;
                        callbacks.on_key = [this](UINT key, bool repeated) {
                          // The rest are keys of the tools.
                          const bool ours =
                              key == VK_F12 || key == VK_F11 ||
                              (GetKeyState(VK_CONTROL) < 0 &&
                               (key == 'T' || key == 'W' || key == VK_TAB ||
                                (GetKeyState(VK_SHIFT) < 0 && (key == 'I' || key == 'J'))));
                          return ours && OnViewKey(key, repeated);
                        };
                        callbacks.on_open = [this, alive](const std::wstring& url) {
                          ui_thread_.Post([this, alive, url] {
                            if (!alive.expired() && IsWebUrl(url)) model_.Add(url, true);
                          });
                        };
                        tools_ = std::make_unique<DevTools>(
                            ComPtr<ICoreWebView2Controller>::Share(controller),
                            ComPtr<ICoreWebView2>::Share(view->core()), std::move(callbacks));
                        if (tools_inspect_)
                          tools_->Inspect(*std::exchange(tools_inspect_, std::nullopt));
                        LayoutTools();
                        // Not when the user went elsewhere meanwhile.
                        if (tools_shown_ && focus_at_start == GetFocus() &&
                            GetForegroundWindow() == parent_) {
                          tools_->Focus();
                        }
                      })
            .get());
    if (FAILED(result)) CloseDevTools();
  });
}

void TabHost::CloseDevTools() {
  if (tools_tab_ == kNoTab) return;
  const TabId inspected = std::exchange(tools_tab_, kNoTab);
  tools_turn_.reset();
  // Out of here before they go: closing them moves the focus, which calls back.
  std::unique_ptr<DevTools> closing = std::move(tools_);
  const HWND window = std::exchange(tools_window_, nullptr);
  LayoutTools();
  closing.reset();  // before the window they are in
  if (window) DestroyWindow(window);
  if (TabView* view = ViewOf(inspected)) view->pickers().Install();  // they turned the protocol off
}

void TabHost::LayoutTools() {
  const TabView* page = ViewOf(tools_tab_);
  const bool show = tools_window_ && page && tools_tab_ == model_.active_id() && tools_allowed_;
  const bool changed = show != tools_shown_;
  tools_shown_ = show;
  if (tools_window_) {
    const RECT r = ToolsBounds();
    const int width = static_cast<int>(r.right - r.left);
    const int height = static_cast<int>(r.bottom - r.top);
    if (show) {
      SetWindowPos(tools_window_, nullptr, r.left, r.top, width, height,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      SetWindowRgn(tools_window_,
                   corners_ > 0
                       ? CreateRoundRectRgn(0, 0, width + 1, height + 1, 2 * corners_, 2 * corners_)
                       : nullptr,
                   TRUE);
      if (tools_) tools_->SetSize(width, height);
    }
    if (tools_ && changed) tools_->SetVisible(show);
    ShowWindow(tools_window_, show ? SW_SHOWNA : SW_HIDE);
  }
  if (!changed) return;
  SetBounds(bounds_);
  if (delegate_) delegate_->OnHostPageChanged();
}

RECT TabHost::Room() const {
  RECT r = bounds_;
  if (side_room_ > 0) r.right = std::max(r.left, r.right - side_room_ - kToolsGap);
  return r;
}

RECT TabHost::SideBounds() const {
  RECT r = bounds_;
  r.left = std::max(r.left, r.right - side_room_);
  return r;
}

void TabHost::SetSideRoom(int width) {
  if (width == side_room_) return;
  side_room_ = width;
  SetBounds(bounds_);
}

RECT TabHost::ToolsBounds() const {
  const RECT room_rect = Room();
  const int room = static_cast<int>(room_rect.right - room_rect.left);
  const int wanted = tools_width_ > 0 ? tools_width_ : room * 2 / 5;
  RECT r = room_rect;
  r.left = r.right - std::clamp(wanted, room / 5, std::max(room * 4 / 5, room / 5));
  return r;
}

RECT TabHost::PageBounds() const {
  RECT r = Room();
  if (!tools_shown_) return r;
  r.right = std::max(r.left, ToolsBounds().left - kToolsGap);
  return r;
}

RECT TabHost::ToolsGap() const {
  if (!tools_shown_) return {};
  const RECT page = PageBounds();
  return {page.right, page.top, page.right + kToolsGap, page.bottom};
}

void TabHost::SetToolsWidth(int pixels) {
  tools_width_ = std::max(pixels, 1);
  LayoutTools();
  SetBounds(bounds_);
}

void TabHost::SetToolsAllowed(bool allowed) {
  if (tools_allowed_ == allowed) return;
  tools_allowed_ = allowed;
  LayoutTools();
}

void TabHost::ResetZoom() {
  TabView* view = ViewOf(model_.active_id());
  if (!view) return;
  view->SetZoom(1);
  OnViewZoom(model_.active_id(), 1);
}

double TabHost::ActiveZoom() const {
  const TabView* view = ViewOf(model_.active_id());
  return view ? view->zoom() : 1;
}

void TabHost::ClearSiteData(const std::wstring& origin) {
  const TabView* view = ViewOf(model_.active_id());
  if (!view || !view->core()) return;
  const std::wstring parameters =
      L"{\"origin\":" + ToJsonString(origin) + L",\"storageTypes\":\"all\"}";
  view->core()->CallDevToolsProtocolMethod(L"Storage.clearDataForOrigin", parameters.c_str(),
                                           nullptr);
}

void TabHost::OnViewZoom(TabId id, double factor) {
  TabView* view = ViewOf(id);
  if (!view) return;
  if (StoreOf(id) != kPrivateStore && zoom_.Set(view->SourceSite(), factor)) {
    engine_.SaveZoom();
  }
  // So that it stays when the page goes on to another: what the user does with the wheel does not.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
    TabView* kept = alive.expired() ? nullptr : ViewOf(id);
    if (kept) kept->KeepZoom();
  });
  if (delegate_ && id == model_.active_id()) delegate_->OnHostZoom(factor);
}

void TabHost::Close(TabId id) {
  const auto it = pages_.find(id);
  const bool asked =
      it != pages_.end() && std::ranges::any_of(it->second.questions, [](const Pending& pending) {
        return pending.question.leaving;
      });
  if (it == pages_.end() || !it->second.view || it->second.problem || asked) {
    model_.Close(id);  // the second time it does not ask
    return;
  }
  if (it->second.closing != 0) return;  // it has a moment to answer
  const uint32_t turn = next_closing_++;
  it->second.closing = turn;
  it->second.view->AskToClose();
  ui_thread_.PostDelayed(kCloseMs, [this, alive = std::weak_ptr<int>(alive_), id, turn] {
    if (alive.expired()) return;
    const auto found = pages_.find(id);
    // It asks the user, or does not answer.
    if (found == pages_.end() || found->second.closing != turn) return;
    model_.Close(id);
  });
}

const TabHost::Pending* TabHost::FrontQuestion() const {
  const auto it = pages_.find(model_.active_id());
  return it == pages_.end() || it->second.questions.empty() ? nullptr
                                                            : &it->second.questions.front();
}

void TabHost::AnswerQuestion(uint32_t serial, std::optional<Answer> answer) {
  for (auto& [id, page] : pages_) {
    const auto it = std::ranges::find(page.questions, serial, &Pending::serial);
    if (it == page.questions.end()) continue;
    const QuestionDone done = std::move(it->done);
    page.questions.erase(it);
    done(std::move(answer));
    if (delegate_) delegate_->OnHostQuestion();
    return;
  }
}

void TabHost::OnViewAsk(TabId id, Question question, QuestionDone done) {
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, question = std::move(question),
                   done = std::move(done)]() mutable {
    const auto it = alive.expired() ? pages_.end() : pages_.find(id);
    if (alive.expired() || it == pages_.end() || !it->second.view ||
        it->second.questions.size() >= kMaxQuestions) {
      done(std::nullopt);
      return;
    }
    auto& questions = it->second.questions;
    if (question.loading) {
      // The engine asks again when it puts something in the place of the page: one answer for both.
      const auto same = std::ranges::find_if(questions, [&question](const Pending& other) {
        return other.question.loading && other.question.title == question.title &&
               other.question.choices == question.choices;
      });
      if (same != questions.end()) {
        same->done = [first = std::move(same->done),
                      second = std::move(done)](std::optional<Answer> answer) {
          second(std::move(answer));
          first(std::nullopt);
        };
        return;
      }
    }
    const bool closing = question.leaving && std::exchange(it->second.closing, 0) != 0;
    Pending pending{next_question_++, std::move(question), std::move(done)};
    // Before what the page can wait for, and after what the user may be writing in.
    const auto place =
        pending.question.urgent
            ? std::ranges::find_if(questions, [](const Pending& p) { return !p.question.urgent; })
            : questions.end();
    questions.insert(place, std::move(pending));
    if (closing) model_.Select(id);  // the user decides
    if (delegate_ && id == model_.active_id()) delegate_->OnHostQuestion();
  });
}

void TabHost::TakeBackStaying(TabId id) {
  const auto it = pages_.find(id);
  if (it == pages_.end()) return;
  std::deque<Pending> gone;
  std::deque<Pending> kept;
  for (Pending& pending : std::exchange(it->second.questions, {})) {
    (pending.question.stays ? gone : kept).push_back(std::move(pending));
  }
  it->second.questions = std::move(kept);
  if (gone.empty()) return;
  TakeBack(std::move(gone));
  if (delegate_) delegate_->OnHostQuestion();
}

void TabHost::TakeBack(std::deque<Pending> questions) {
  for (const Pending& pending : questions) pending.done(std::nullopt);
}

void TabHost::OnViewPermission(TabId id) { RefreshPermissionsOf(StoreOf(id)); }

const std::vector<SitePermission>& TabHost::permissions() const {
  static const std::vector<SitePermission> none;
  const auto it = permissions_.find(ActiveStore());
  return it == permissions_.end() ? none : it->second;
}

void TabHost::RefreshPermissions() { RefreshPermissionsOf(ActiveStore()); }

void TabHost::RefreshPermissionsOf(const std::wstring& store) {
  const StoreHandle handle = StoreOf(store);
  if (!handle) return;
  ListPermissions(
      handle, [this, alive = std::weak_ptr<int>(alive_), store](std::vector<SitePermission> all) {
        if (alive.expired() || !StoreOf(store)) return;
        permissions_[store] = std::move(all);
        if (delegate_) delegate_->OnHostPermissions();
      });
}

void TabHost::ForgetPermission(const SitePermission& permission) {
  if (const StoreHandle handle = StoreOf(ActiveStore())) {
    sill::ForgetPermission(handle, permission, [this, alive = std::weak_ptr<int>(alive_)] {
      if (!alive.expired()) RefreshPermissions();
    });
  }
}

bool TabHost::MayCapture(const Tab& tab) const {
  // The engine does not say when a page that was allowed before uses them.
  const auto it = permissions_.find(StoreOf(tab.id));
  return it != permissions_.end() &&
         std::ranges::any_of(it->second, [&tab](const SitePermission& one) {
           return one.allowed &&
                  (one.kind == PermissionKind::kCamera ||
                   one.kind == PermissionKind::kMicrophone) &&
                  Host(one.origin) == Host(tab.url);
         });
}

bool TabHost::IsBusy(TabId id) const {
  const auto it = pages_.find(id);
  const Tab* tab = model_.Find(id);
  return it != pages_.end() && it->second.view && tab &&
         (id == tools_tab_ || !it->second.questions.empty() || MayCapture(*tab) ||
          it->second.view->IsBusy());
}

void TabHost::OnViewPick(TabId id, long long context, PickRequest request) {
  // Not inside the engine's own call.
  ui_thread_.Post(
      [this, alive = std::weak_ptr<int>(alive_), id, context, request = std::move(request)] {
        if (alive.expired() || !delegate_) return;
        TabView* view = ViewOf(id);
        if (!view) return;
        const RECT page = PageBounds();
        const LONG left = page.left + request.x;
        const LONG top = page.top + request.y;
        // Only what is seen of it: a page may not cover what is around.
        const RECT whole{left, top, left + request.width, top + request.height};
        RECT seen{};
        // A sign-in is only offered to the site that is in front, whatever the page says.
        const bool secret = request.kind == PickRequest::Kind::kLogin ||
                            request.kind == PickRequest::Kind::kAddress ||
                            request.kind == PickRequest::Kind::kCard;
        // A card only where nobody on the way reads it.
        const bool open = request.kind == PickRequest::Kind::kCard &&
                          !request.value.starts_with(L"https://") &&
                          !request.value.starts_with(L"http://localhost:");
        const bool wrong = secret && (open || request.value != OriginOf(view->Source()) ||
                                      StoreOf(id) == kPrivateStore);
        if (wrong || id != model_.active_id() || !view->visible() ||
            !IntersectRect(&seen, &whole, &page)) {
          view->pickers().Closed(context, request.turn);
          return;
        }
        delegate_->OnHostPickClosed();  // the one before
        pick_tab_ = id;
        pick_context_ = context;
        pick_turn_ = request.turn;
        pick_origin_ = secret ? request.value : std::wstring();
        delegate_->OnHostPick(request, seen);
      });
}

void TabHost::OnViewHere(TabId id, long long context, const std::wstring& origin) {
  if (!knows_logins_ || StoreOf(id) == kPrivateStore || !knows_logins_(origin)) return;
  if (TabView* view = ViewOf(id)) view->pickers().Quiet(context);
}

void TabHost::OnViewPickClosed(TabId id) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
    if (!alive.expired() && delegate_ && id == model_.active_id()) delegate_->OnHostPickClosed();
  });
}

void TabHost::OnViewHeldKey(TabId id, const std::wstring& key) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, key] {
    if (!alive.expired() && delegate_ && id == model_.active_id()) delegate_->OnHostHeldKey(key);
  });
}

void TabHost::Choose(std::optional<int> index) {
  TabView* view = ViewOf(std::exchange(pick_tab_, kNoTab));
  if (!view) return;
  if (index) {
    view->pickers().Choose(pick_context_, pick_turn_, *index);
  } else {
    view->pickers().Closed(pick_context_, pick_turn_);
  }
}

void TabHost::FillLogin(const std::wstring& user, const std::wstring& password) {
  TabView* view = ViewOf(std::exchange(pick_tab_, kNoTab));
  if (!view || pick_origin_.empty() || pick_origin_ != OriginOf(view->Source())) return;
  view->pickers().Fill(pick_context_, pick_turn_, pick_origin_, user, password);
}

TabHost::FormPlace TabHost::TakeForm() {
  return {std::exchange(pick_tab_, kNoTab), pick_context_, pick_turn_, pick_origin_};
}

void TabHost::FillForm(const FormPlace& place, const std::wstring& values) {
  TabView* view = ViewOf(place.tab);
  if (!view || place.tab != model_.active_id() || place.origin.empty() ||
      place.origin != OriginOf(view->Source())) {
    return;
  }
  view->pickers().FillForm(place.context, place.turn, place.origin, values);
}

void TabHost::SetEngineFill(bool on) {
  if (on == engine_fill_) return;
  engine_fill_ = on;
  for (auto& [id, page] : pages_) {
    if (page.view) page.view->SetEngineFill(on);
  }
}

void TabHost::HoldKeys(bool hold) {
  if (hold) held_tab_ = model_.active_id();
  if (TabView* view = ViewOf(held_tab_)) view->pickers().KeepKeys(hold);
  if (!hold) held_tab_ = kNoTab;
}

void TabHost::OnViewEntered(TabId id, const std::wstring& origin, const std::wstring& user,
                            const std::wstring& password) {
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id,
                   login = Login{.origin = origin, .user = user, .password = password}]() mutable {
    if (alive.expired() || !on_login_) return;
    const auto it = pages_.find(id);
    if (it == pages_.end() || !it->second.view || it->second.store == kPrivateStore ||
        login.origin != OriginOf(it->second.view->Source())) {
      return;
    }
    Page& page = it->second;
    if (login.password.empty()) {
      page.user = login.user;
      page.user_origin = login.origin;
      return;
    }
    if (login.user.empty() && page.user_origin == login.origin) login.user = page.user;
    page.user.clear();  // what comes after is not its password
    page.user_origin.clear();
    on_login_(id, std::move(login));
  });
}

void TabHost::PutValue(const std::wstring& value, bool last) {
  TabView* view = ViewOf(pick_tab_);
  if (last) pick_tab_ = kNoTab;
  if (view) view->pickers().Put(pick_context_, pick_turn_, value, last);
}

void TabHost::AskUnsaved(std::function<void(std::vector<TabId>)> answer) {
  struct Waiting {
    size_t left = 0;
    std::vector<TabId> unsaved;
    std::function<void(std::vector<TabId>)> answer;
  };
  const auto waiting = std::make_shared<Waiting>();
  waiting->answer = std::move(answer);
  waiting->left = 1;  // until all of them were asked
  // Told once, from here or when a page does not answer.
  const auto end = [alive = std::weak_ptr<int>(alive_), waiting] {
    if (alive.expired() || !waiting->answer) return;
    std::exchange(waiting->answer, nullptr)(std::move(waiting->unsaved));
  };
  for (const auto& [id, page] : pages_) {
    if (!page.view || page.problem) continue;
    ++waiting->left;
    page.view->AskUnsaved([post = ui_thread_.Poster(), waiting, end, tab = id](bool unsaved) {
      if (unsaved) waiting->unsaved.push_back(tab);
      if (--waiting->left == 0) post(end);
    });
  }
  if (--waiting->left == 0) {
    end();
  } else {
    ui_thread_.PostDelayed(kUnsavedMs, end);
  }
}

void TabHost::OnViewOutside(const std::wstring& uri) {
  if (delegate_) delegate_->OnHostOutside(uri);
}

void TabHost::OnViewProblem(TabId id, std::optional<PageProblem> problem) {
  const auto it = pages_.find(id);
  if (it == pages_.end() || (!problem && !it->second.problem)) return;
  it->second.problem = std::move(problem);
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
    if (!alive.expired()) ShowProblem(id);
  });
}

void TabHost::ShowProblem(TabId id) {
  const auto it = pages_.find(id);
  if (it == pages_.end() || !it->second.view) return;
  if (it->second.problem) {
    const bool focused = id == model_.active_id() && GetForegroundWindow() == parent_;
    it->second.view->Hide();
    if (focused) SetFocus(parent_);
  } else {
    ShowIfActive(id);
  }
  if (delegate_ && id == model_.active_id()) delegate_->OnHostPageChanged();
}

const PageProblem* TabHost::Problem() const {
  const auto it = pages_.find(model_.active_id());
  return it != pages_.end() && it->second.view && it->second.problem ? &*it->second.problem
                                                                     : nullptr;
}

void TabHost::IgnoreProblem() {
  TabView* view = ViewOf(model_.active_id());
  const PageProblem* problem = Problem();
  if (!view || !problem || !problem->can_continue || view->bad_certificate().empty()) return;
  certificates_.emplace(ActiveStore(), view->bad_certificate_host(), view->bad_certificate());
  view->Reload();
}

bool TabHost::OnViewCertificate(TabId id, const std::wstring& host, const std::wstring& pem) {
  return certificates_.contains({StoreOf(id), host, pem});
}

bool TabHost::IsCertificateIgnored(std::wstring_view url) const {
  if (!url.starts_with(L"https://")) return false;
  const std::wstring host = Host(url);
  return std::ranges::any_of(certificates_, [&host, store = ActiveStore()](const auto& one) {
    return std::get<0>(one) == store && std::get<1>(one) == host;
  });
}

void TabHost::OnViewStatus(TabId id, std::wstring text) {
  if (delegate_ && id == model_.active_id()) delegate_->OnHostStatus(text);
}

void TabHost::OnViewNotice(TabId id, std::shared_ptr<PageNotice> notice, std::wstring origin) {
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, notice = std::move(notice),
                   origin = std::move(origin)] {
    if (!alive.expired() && delegate_ && pages_.contains(id)) {
      delegate_->OnHostNotice(id, notice, origin);
    }
  });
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
  engine_.FlushZoom();
  delegate_ = nullptr;
  extension_events_.Clear();
  RemoveAllPages();
}

void TabHost::ToggleBlocking() {
  const TabId id = model_.active_id();
  const Tab* tab = model_.Find(id);
  if (!tab || !ViewOf(id) || StoreOf(id) == kPrivateStore) return;  // it would be written down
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

void TabHost::SetCountBlocked(bool on) {
  if (on == count_blocked_) return;
  count_blocked_ = on;
  for (auto& [id, page] : pages_) {
    if (!page.view) continue;
    if (on && blocker_.enabled()) page.view->CountBlocked();
    if (!on) page.view->StopCounting(/*turn_off=*/id != tools_tab_);  // the tools need it
  }
}

void TabHost::ToggleReadingView(TabId id, bool dark) {
  if (TabView* view = ViewOf(id)) view->ToggleReadingView(dark);
}

bool TabHost::ShowEngineDownloads(TabId id, bool show) {
  TabView* view = ViewOf(id);
  return view && view->ShowEngineDownloads(show);
}

void TabHost::ToggleFloatingVideo(TabId id) {
  if (TabView* view = ViewOf(id)) view->ToggleFloatingVideo();
}

uint32_t TabHost::BlockedOn(TabId id) const {
  const TabView* view = ViewOf(id);
  return view ? view->blocked() : 0;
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
  page.store = StoreOf(id);
  page.stopped = false;
  page.failed = false;
  const std::weak_ptr<int> alive = alive_;
  environment_.Get([this, alive, id, generation, store = page.store,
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
    if (FAILED(CreateController(environment, parent_, store, handler.get()))) {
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
  if (blocker_.enabled() && count_blocked_) view->CountBlocked();
  view->SetEngineFill(engine_fill_);  // kept by the engine for the whole profile
  it->second.view = std::move(view);
  ApplyScheme(it->second.view->core());
  if (const Tab* tab = model_.Find(id); tab && tab->muted) it->second.view->SetMuted(true);
  if (!permissions_.contains(it->second.store)) RefreshPermissionsOf(it->second.store);
  blocker_.OnViewCreated(it->second.store);
  if (it->second.store != kPrivateStore) extensions_.Update(it->second.store);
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
  if (pages_[id].problem) return;      // drawn by the window
  view->Show(PageBounds());
  if (corners_ > 0) ApplyCorners();
  const HWND focus = GetFocus();
  if (GetForegroundWindow() == parent_ && (focus == parent_ || !focus)) view->Focus();
}

void TabHost::SetBounds(const RECT& bounds) {
  bounds_ = bounds;
  if (tools_shown_) LayoutTools();
  if (TabView* view = ViewOf(model_.active_id())) view->SetBounds(PageBounds());
  if (corners_ > 0) ApplyCorners();
}

void TabHost::SetColorScheme(ThemeChoice choice) {
  if (scheme_ == choice) return;
  scheme_ = choice;
  for (const auto& [id, page] : pages_) {
    if (page.view) ApplyScheme(page.view->core());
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
      const RECT page = PageBounds();
      const int width = static_cast<int>(page.right - page.left);
      const int height = static_cast<int>(page.bottom - page.top);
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
                           const bool idle = !IsBusy(model_.active_id());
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
  if (tools_) tools_->NotifyMoved();
}

void TabHost::OnActiveTabChanged(TabId previous, TabId current) {
  // Show the new page before hiding the old one, so the window never flashes.
  EnsureLive(current);
  LayoutTools();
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
  if (delegate_ && tab) delegate_->OnHostIcon(tab->url, png, StoreOf(id) != kPrivateStore);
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

void TabHost::OnViewSound(TabId id, bool playing) {
  if (playing) LabelSound(kLabelAttempts);
  // Not inside the engine's own call.
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, playing] {
    if (!alive.expired() && pages_.contains(id)) model_.SetSounding(id, playing);
  });
}

void TabHost::SetMuted(TabId id, bool muted) {
  model_.SetMuted(id, muted);
  if (TabView* view = ViewOf(id)) view->SetMuted(muted);
}

void TabHost::LabelSound(int attempts) {
  // The sound starts a moment after the page says so.
  if (attempts == 0) return;
  ui_thread_.PostDelayed(kLabelDelayMs, [this, alive = std::weak_ptr<int>(alive_), attempts] {
    if (alive.expired()) return;
    const std::vector<uint32_t> ids = environment_.ProcessIds();
    if (!LabelAudioSessions(ids, L"Sill", ExecutablePath())) LabelSound(attempts - 1);
  });
}

void TabHost::OnViewHistory(TabId id) {
  if (delegate_ && id == model_.active_id()) delegate_->OnHostPageChanged();
}

void TabHost::OnViewContent(TabId id, std::wstring url, bool error) {
  if (id == find_tab_) {
    // What was found is gone with the page.
    if (TabView* view = ViewOf(id)) view->StopFind();
    if (delegate_) delegate_->OnHostFound(0, 0);
  }
  TabView* view = ViewOf(id);
  if (!view) return;
  // They were of the document before, unless it is what the new one waits for.
  auto gone = std::make_shared<std::deque<Pending>>();
  std::deque<Pending> kept;
  for (Pending& pending : std::exchange(pages_[id].questions, {})) {
    (pending.question.stays || (error && pending.question.loading) ? kept : *gone)
        .push_back(std::move(pending));
  }
  pages_[id].questions = std::move(kept);
  if (!gone->empty()) {
    // Not inside the engine's own call.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id, questions = std::move(gone)] {
      TakeBack(std::move(*questions));
      if (!alive.expired() && delegate_ && id == model_.active_id()) delegate_->OnHostQuestion();
    });
  }
  if (error) return;
  view->SetZoom(zoom_.Of(Host(url)));
  if (!url.starts_with(L"http")) return;
  const std::wstring script = blocker_.HideScript(Host(url));
  if (!script.empty()) view->Run(script);
}

void TabHost::OnViewMoved(TabId id) { NoteVisit(id); }

void TabHost::OnViewDownload(TabId id, DownloadStart& start) {
  if (on_download_) on_download_(id, start, StoreOf(id) == kPrivateStore);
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
        on_visit_(id, tab->url, tab->title);
      });
}

bool TabHost::ClearBrowsingData() {
  const StoreHandle handle = StoreOf(ActiveStore());
  if (!handle) return false;
  const auto profile2 = SILL_AS(handle->profile, ICoreWebView2Profile2);
  return profile2 && SUCCEEDED(profile2->ClearBrowsingDataAll(nullptr));
}

bool TabHost::MakeExtensionView(NativeWindow parent, ExtensionView::Events events,
                                std::function<void(std::unique_ptr<ExtensionView>)> made) {
  const std::wstring store = ActiveStore();
  if (store == kPrivateStore || !StoreOf(store)) return false;  // it would start the engine
  environment_.Get([parent, store, events = std::move(events),
                    made](ICoreWebView2Environment* environment) mutable {
    if (!environment) {
      made(nullptr);
      return;
    }
    const HRESULT result =
        CreateController(environment, parent, store,
                         SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                                       [made, events = std::move(events)](
                                           HRESULT status, ICoreWebView2Controller* controller) {
                                         made(SUCCEEDED(status) && controller
                                                  ? MakeExtensionViewOf(controller, events)
                                                  : nullptr);
                                       })
                             .get());
    if (FAILED(result)) made(nullptr);
  });
  return true;
}

void TabHost::ForgetPrivate() {
  permissions_.erase(kPrivateStore);
  blocker_.Forget(kPrivateStore);
  std::erase_if(certificates_, [](const auto& one) { return std::get<0>(one) == kPrivateStore; });
}

void TabHost::DeleteStore(const std::wstring& store, std::function<void()> done) {
  if (store.empty() || store == kPrivateStore || !parent_) return;
  permissions_.erase(store);
  blocker_.Forget(store);
  extensions_.Forget(store);
  // Only a view of it can name it to the engine.
  environment_.Get([this, alive = std::weak_ptr<int>(alive_), store,
                    done = std::move(done)](ICoreWebView2Environment* environment) {
    if (alive.expired() || !environment) return;
    CreateController(
        environment, parent_, store,
        SILL_CALLBACK(CreateCoreWebView2ControllerCompletedHandler,
                      [alive, done](HRESULT status, ICoreWebView2Controller* controller) {
                        ComPtr<ICoreWebView2> view;
                        ComPtr<ICoreWebView2Profile> profile;
                        if (FAILED(status) || !controller) return;
                        if (SUCCEEDED(controller->get_CoreWebView2(view.Out()))) {
                          const auto view13 = SILL_AS(view, ICoreWebView2_13);
                          if (view13) view13->get_Profile(profile.Out());
                        }
                        const auto profile8 = profile ? SILL_AS(profile, ICoreWebView2Profile8)
                                                      : ComPtr<ICoreWebView2Profile8>();
                        // Closes the view too, once the engine is done.
                        if (!profile8 || FAILED(profile8->Delete())) {
                          controller->Close();
                        } else if (!alive.expired()) {
                          done();
                        }
                      })
            .get());
  });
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
  // In the space in front: that of another would be opened in the wrong one.
  if (IsInternalUrl(uri.c_str()) || !model_.IsHere(opener) ||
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
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), opener, url = std::move(url),
                   background,
                   request = std::make_shared<WindowRequest>(
                       ui_thread_.Poster(),
                       ComPtr<ICoreWebView2NewWindowRequestedEventArgs>::Share(args), deferral)] {
    if (alive.expired() || !model_.IsHere(opener)) return;
    const TabId id = model_.Add({}, false, link_last_);
    // Taken out when given, so that the page is told at once and not when the function goes.
    auto waiting = std::make_shared<std::shared_ptr<WindowRequest>>(request);
    CreateView(id, [waiting](TabView& view) {
      (*waiting)->Give(view.core());
      waiting->reset();
    });
    model_.SetUrl(id, url);
    model_.Join(id, opener);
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
    // Every page tells of the same end, and the first that does is enough.
    if (alive.expired() || !ViewOf(id)) return;
    if (whole_browser) {
      engine_.OnGone();
      return;
    }
    const TabId active = model_.active_id();
    if (RemovePage(id) && id == active) pages_[active].stopped = true;
    if (delegate_) {
      if (id == active) delegate_->OnHostFullscreen(false);
      delegate_->OnHostPageChanged();
    }
  });
}

void TabHost::OnEngineGone() {
  if (!delegate_) return;
  std::vector<TabId> ids;
  for (const auto& [tab, page] : pages_) ids.push_back(tab);
  RemoveAllPages();
  for (const TabId tab : ids) model_.SetSounding(tab, false);
  if (on_engine_gone_) on_engine_gone_();
  // A page of Sill, or a blank tab, lost nothing.
  if (std::ranges::find(ids, model_.active_id()) != ids.end()) {
    pages_[model_.active_id()].stopped = true;
  }
  delegate_->OnHostFullscreen(false);
  delegate_->OnHostPageChanged();
}

std::optional<TabHost::Moved> TabHost::Take(TabId id) {
  if (id == tools_tab_) CloseDevTools();
  if (id == held_tab_) HoldKeys(false);
  if (id == find_tab_) StopFind();
  if (id == pick_tab_) pick_tab_ = kNoTab;
  auto node = pages_.extract(id);
  if (node.empty()) return std::nullopt;
  Page& page = node.mapped();
  TakeBack(std::exchange(page.questions, {}));
  if (delegate_) {
    delegate_->OnHostQuestion();
    delegate_->OnHostLoading(id, false);
  }
  if (!page.view || page.problem) return std::nullopt;  // it starts again there
  return Moved{.view = std::move(page.view),
               .store = std::move(page.store),
               .visited = std::move(page.visited)};
}

void TabHost::Put(TabId id, Moved moved) {
  moved.view->MoveTo(this, parent_);
  Page& page = pages_[id];
  page.view = std::move(moved.view);
  page.store = std::move(moved.store);
  page.visited = std::move(moved.visited);
  if (!permissions_.contains(page.store)) RefreshPermissionsOf(page.store);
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
    state.busy = !state.visible && (refused || page.store == kPrivateStore || IsBusy(id));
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
  if (id == model_.active_id() || IsBusy(id)) return;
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
  if (it->second.view) return it->second.problem ? PageStatus::kProblem : PageStatus::kLive;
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

bool TabHost::RemovePage(TabId id) {
  if (id == tools_tab_) CloseDevTools();
  auto node = pages_.extract(id);
  if (node.empty()) return false;
  model_.SetSounding(id, false);
  // The page must not wait for an answer while it is closed.
  if (!node.mapped().questions.empty()) {
    TakeBack(std::exchange(node.mapped().questions, {}));
    if (delegate_) delegate_->OnHostQuestion();
  }
  return true;
}

void TabHost::RemoveAllPages() {
  CloseDevTools();
  std::map<TabId, Page> closing = std::exchange(pages_, {});
  for (auto& [id, page] : closing) TakeBack(std::exchange(page.questions, {}));
  if (delegate_) delegate_->OnHostQuestion();
}

}  // namespace sill
