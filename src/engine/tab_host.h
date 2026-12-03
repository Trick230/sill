// Connects the tab model to live pages: creates them on demand and discards them.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "core/discard_policy.h"
#include "core/passwords.h"
#include "core/settings.h"
#include "core/site_zoom.h"
#include "core/tab_model.h"
#include "engine/blocker.h"
#include "engine/dev_tools.h"
#include "engine/environment.h"
#include "engine/extension_events.h"
#include "engine/extensions.h"
#include "engine/permissions.h"
#include "engine/tab_view.h"
#include "platform/ui_thread.h"

namespace sill {

class TabHostDelegate {
 public:
  virtual bool OnHostKey(UINT virtual_key, bool repeated) = 0;
  // At a point of the window. `done` has to be called.
  virtual void OnHostMenu(std::vector<MenuItem> items, POINT point,
                          std::function<void(std::optional<int>)> done) = 0;
  virtual void OnHostFound(int index, int count) = 0;
  // `place` is the control, in the window.
  virtual void OnHostPick(const PickRequest& request, const RECT& place) = 0;
  virtual void OnHostPickClosed() = 0;
  virtual void OnHostHeldKey(const std::wstring& key) = 0;
  virtual void OnHostQuestion() = 0;  // another one is in front, or none
  virtual void OnHostStatus(const std::wstring& text) = 0;
  virtual void OnHostZoom(double factor) = 0;
  virtual void OnHostNotice(TabId id, ComPtr<ICoreWebView2Notification> notice,
                            const std::wstring& origin) = 0;
  virtual void OnHostOutside(const std::wstring& uri) = 0;
  virtual void OnHostPermissions() = 0;  // the list changed
  virtual void OnHostFullscreen(bool on) = 0;
  // The page area has something new to say: a page appeared, stopped or could not start.
  virtual void OnHostPageChanged() = 0;
  virtual void OnHostLoading(TabId id, bool loading) = 0;
  virtual void OnHostPageFocused() = 0;  // the user went into the page
  // One that is not kept is of a private page.
  virtual void OnHostIcon(const std::wstring& url, const std::string& png, bool keep) = 0;

 protected:
  ~TabHostDelegate() = default;
};

enum class PageStatus { kBlank, kStarting, kLive, kStopped, kEngineMissing, kInternal, kProblem };

class TabHost : public TabModelObserver, public TabViewDelegate {
 public:
  struct Config {
    std::wstring user_data_dir;
    std::wstring blocker_dir;
    std::wstring extensions_dir;
    std::function<void()> on_extensions;  // the list changed
    std::vector<std::wstring> filter_lists;
    // Of those, the ones whose script filters may do anything.
    std::vector<std::wstring> trusted_lists;
    std::wstring user_filters;  // a file of the user's own filters, read with the lists
    DiscardLimits limits;
    std::function<uint64_t()> clock;
    std::function<void(TabId id, const std::wstring& url, const std::wstring& title)> on_visit;
    // That holds the cookies and the rest of a tab.
    std::function<std::wstring(TabId id)> store_of;
    std::function<void(TabId id, ICoreWebView2DownloadStartingEventArgs*, bool is_private)>
        on_download;
    std::function<void()> on_engine_gone;
    SiteZoom zoom;
    std::function<void(const SiteZoom&)> on_zoom;
    // A sign-in that was sent to the site of the tab.
    std::function<void(TabId id, Login login)> on_login;
    // Whether Sill keeps passwords for this origin.
    std::function<bool(const std::wstring& origin)> knows_logins;
  };

  TabHost(TabModel& model, UiThread& ui_thread, Config config);
  ~TabHost();
  TabHost(const TabHost&) = delete;
  TabHost& operator=(const TabHost&) = delete;

  void Attach(HWND parent, TabHostDelegate* delegate) {
    parent_ = parent;
    delegate_ = delegate;
  }

  void Navigate(TabId id, std::wstring url);
  // Starts the engine for the blank active tab, so the address being typed opens at once.
  void Warm();
  void ReloadStopped();  // brings back the active page after it stopped
  void Reload();         // the active page, stopped or not
  void Find(const std::wstring& text, bool forward);  // in the active page
  void StopFind();                                    // wherever it was
  // The developer tools of the active page, beside it. Closes them when they are there.
  void ToggleDevTools();
  bool tools_visible() const { return tools_shown_; }
  // Room kept at the right for the side panel of an extension; 0 for none.
  void SetSideRoom(int width);
  RECT SideBounds() const;
  // For the tests: 0 none, 1 their place is there, 2 their view, 3 they show the page.
  int tools_stage() const;
  RECT ToolsGap() const;  // between the page and them, where they are resized
  void SetToolsWidth(int pixels);
  void SetToolsAllowed(bool allowed);  // not over a page that fills the screen// Closes the tab,
                                       // unless its page asks not to be left and the user stays.
  void Close(TabId id);
  void SetMuted(TabId id, bool muted);
  void ToggleFloatingVideo(TabId id);
  void ToggleReadingView(TabId id, bool dark);
  bool ShowEngineDownloads(TabId id, bool show);  // over its page
  void ResetZoom();
  double ActiveZoom() const;  // of the page in front, 1 when it has none
  // Cookies, storage and cache of one origin, in the profile of the page in front.
  void ClearSiteData(const std::wstring& origin);
  // What was chosen where OnHostPick asked, or nothing.
  void Choose(std::optional<int> index);
  void PutValue(const std::wstring& value, bool last);
  void FillLogin(const std::wstring& user, const std::wstring& password);
  // The form that was asked about, for later: the user may be asked something first.
  struct FormPlace {
    TabId tab = kNoTab;
    long long context = -1;
    int turn = 0;
    std::wstring origin;
  };
  FormPlace TakeForm();
  // Only while its page is the one in front, of the same origin. `values` is of ToScript.
  void FillForm(const FormPlace& place, const std::wstring& values);
  // Whether the engine fills addresses itself, in every page.
  void SetEngineFill(bool on);
  void HoldKeys(bool hold);  // of the active page, or no longer of the one that it was
  // Tabs whose page would ask not to be left, in a moment.
  void AskUnsaved(std::function<void(std::vector<TabId>)> answer);
  // The first that waits in the active tab, or null.
  struct Pending {
    uint32_t serial = 0;
    Question question;
    QuestionDone done;
  };
  const Pending* FrontQuestion() const;
  void AnswerQuestion(uint32_t serial, std::optional<Answer> answer);
  // Of Sill, over a page.
  void Ask(TabId id, Question question, QuestionDone done) {
    OnViewAsk(id, std::move(question), std::move(done));
  }
  // Those that stay whatever page comes.
  void TakeBackStaying(TabId id);
  const PageProblem* Problem() const;  // of the active page
  void IgnoreProblem();                // the user takes the risk
  // What sites were allowed and refused, as far as it is known.
  const std::vector<SitePermission>& permissions() const;
  void RefreshPermissions();
  void ForgetPermission(const SitePermission& permission);
  Extensions& extensions() { return extensions_; }
  ExtensionEvents& extension_events() { return extension_events_; }
  // Of the space in front.
  std::wstring ActiveStore() const { return StoreOf(model_.active_id()); }
  bool MakeView(HWND parent, std::function<void(ICoreWebView2Controller*)> made);
  void GoBack();
  void GoForward();
  bool CanGoBack() const;
  bool CanGoForward() const;
  void CloseAll();                                // before the parent window is destroyed
  void SetLinkLast(bool on) { link_last_ = on; }  // new tabs of pages: after all, or next to it
  void SetLimits(const DiscardLimits& limits) { limits_ = limits; }
  void SetStrict(bool strict) { blocker_.SetStrict(strict); }
  // Counting what blocking stops costs pages about 15% of their loading, so it is a choice.
  void SetCountBlocked(bool on);
  void SetFilterLists(std::vector<std::wstring> lists) { blocker_.SetLists(std::move(lists)); }
  void CheckUserFilters() { blocker_.CheckUserFilters(); }
  // Cookies, cache and the rest, of every site. False when the engine does not run.
  bool ClearBrowsingData();
  // With everything in it. Its pages are gone already. `done` once the engine did.
  void DeleteStore(const std::wstring& store, std::function<void()> done);
  void ForgetPrivate();   // once its tabs are closed
  void ToggleBlocking();  // on the site of the active page, which is loaded again
  // Sites where blocking is off.
  std::vector<std::wstring> AllowedSites() const;
  void BlockAgain(const std::wstring& site);
  bool IsBlockingOff(std::wstring_view url) const;
  // Requests that blocking stopped on the page of this tab, or 0 when it is not live.
  uint32_t BlockedOn(TabId id) const;
  bool IsCertificateIgnored(std::wstring_view url) const;
  bool rules_installed() const { return blocker_.rules_installed(); }
  void SetBounds(const RECT& bounds);
  // Of pages that have both.
  void SetColorScheme(ThemeChoice choice);
  void SetCorners(int radius);  // of the pages, in pixels
  void SetBackground(COLORREF color) { background_ = color; }
  void SetWindowVisible(bool visible);
  void FocusPage();
  void NotifyMoved();

  // Suspends and discards background pages. Cheap when there is at most one live page.
  void Maintain(bool low_memory);

  PageStatus ActiveStatus() const;
  size_t live_count() const;
  size_t suspended_count() const;
  uint64_t CommitMb() const { return environment_.CommitMb(); }

  // TabModelObserver
  void OnTabsChanged() override {}
  void OnActiveTabChanged(TabId previous, TabId current) override;
  void OnTabClosing(TabId id) override;

  // TabViewDelegate
  void OnViewTitle(TabId id, std::wstring title) override;
  void OnViewUrl(TabId id, std::wstring url) override;
  bool OnViewNavigating(TabId id, const std::wstring& url) override;
  std::wstring OnViewScript(const std::wstring& url) override;
  void OnViewLoading(TabId id) override;
  void OnViewContent(TabId id, std::wstring url, bool error) override;
  void OnViewLoaded(TabId id, bool ok) override;
  void OnViewMoved(TabId id) override;
  void OnViewDownload(TabId id, ICoreWebView2DownloadStartingEventArgs* args) override;
  void OnViewSound(TabId id, bool playing) override;
  void OnViewHistory(TabId id) override;
  void OnViewIcon(TabId id, const std::string& png) override;
  void OnViewNewWindow(TabId opener, ICoreWebView2NewWindowRequestedEventArgs* args) override;
  void OnViewCloseRequested(TabId id) override;
  void OnViewProcessGone(TabId id, bool whole_browser) override;
  void OnViewFullscreen(TabId id, bool on) override;
  void OnViewMenu(TabId id, std::vector<MenuItem> items, POINT point,
                  std::function<void(std::optional<int>)> done) override;
  void OnViewInspect(TabId id, POINT point) override;
  void OnViewFound(TabId id, int index, int count) override;
  void OnViewAsk(TabId id, Question question, QuestionDone done) override;
  void OnViewPermission(TabId id) override;
  void OnViewOutside(const std::wstring& uri) override;
  void OnViewProblem(TabId id, std::optional<PageProblem> problem) override;
  bool OnViewCertificate(TabId id, const std::wstring& host, const std::wstring& pem) override;
  void OnViewPick(TabId id, long long context, PickRequest request) override;
  void OnViewPickClosed(TabId id) override;
  void OnViewHere(TabId id, long long context, const std::wstring& origin) override;
  void OnViewEntered(TabId id, const std::wstring& origin, const std::wstring& user,
                     const std::wstring& password) override;
  void OnViewHeldKey(TabId id, const std::wstring& key) override;
  void OnViewStatus(TabId id, std::wstring text) override;
  void OnViewZoom(TabId id, double factor) override;
  void OnViewNotice(TabId id, ComPtr<ICoreWebView2Notification> notice,
                    std::wstring origin) override;
  bool OnViewKey(UINT virtual_key, bool repeated) override;
  void OnViewFocused() override {
    if (delegate_) delegate_->OnHostPageFocused();
  }

 private:
  struct Page {
    std::unique_ptr<TabView> view;
    std::wstring store;       // of its view
    uint32_t generation = 0;  // rejects a view created for an earlier request
    double restore_scroll = 0;
    uint64_t probe_started_ms = 0;               // non-zero while a discard probe is in flight
    uint64_t refused_last_used_ms = UINT64_MAX;  // unsent input found at this last use
    std::wstring visited;                        // the address that was last told to on_visit
    bool stopped = false;
    bool failed = false;
    std::deque<Pending> questions;
    std::optional<PageProblem> problem;
    std::wstring user;  // that was sent before its password, of `user_origin`
    std::wstring user_origin;
    uint32_t closing = 0;  // the turn of an ask to close that was not answered yet
  };
  using ViewReady = std::function<void(TabView&)>;

  void EnsureLive(TabId id);
  void CreateView(TabId id, ViewReady ready);
  void OnControllerCreated(TabId id, uint32_t generation, ICoreWebView2Controller* controller,
                           const ViewReady& ready);
  void FailPage(TabId id, uint32_t generation);
  void NoteVisit(TabId id);
  void ApplyScheme(ICoreWebView2* view) const;
  void ApplyCorners() const;
  void OpenDevTools(TabId id, std::optional<POINT> inspect);
  void CloseDevTools();
  void LayoutTools();
  RECT Room() const;        // of the pages and the tools, without that of the side panel
  RECT PageBounds() const;  // without the room of the tools
  RECT ToolsBounds() const;
  void ShowIfActive(TabId id);
  void LabelSound(int attempts);
  void SuspendWhileHidden(bool was_idle);
  void CoolDownLater(TabId id);
  void StartDiscard(TabId id);
  void FinishDiscard(TabId id, ProbeResult result);
  TabView* ViewOf(TabId id) const;
  // Closing a view makes Windows move the focus, which calls back into this object, so pages leave
  // the map before they are destroyed.
  bool RemovePage(TabId id);
  void RemoveAllPages();
  void TakeBack(std::deque<Pending> questions);
  void ShowProblem(TabId id);
  ICoreWebView2* AnyView(const std::wstring& store) const;
  std::wstring StoreOf(TabId id) const { return store_of_ ? store_of_(id) : std::wstring(); }
  bool MayCapture(const Tab& tab) const;
  void RefreshPermissionsOf(const std::wstring& store);
  bool IsBusy(TabId id) const;  // closing it now would lose something

  TabModel& model_;
  UiThread& ui_thread_;
  DiscardLimits limits_;
  std::function<uint64_t()> clock_;
  std::function<void(TabId, const std::wstring&, const std::wstring&)> on_visit_;
  std::function<std::wstring(TabId)> store_of_;
  std::function<void(TabId, ICoreWebView2DownloadStartingEventArgs*, bool)> on_download_;
  std::function<void()> on_engine_gone_;
  SiteZoom zoom_;
  bool zoom_saving_ = false;
  std::function<void(const SiteZoom&)> on_zoom_;
  std::function<void(TabId, Login)> on_login_;
  std::function<bool(const std::wstring& origin)> knows_logins_;
  std::map<std::wstring, std::vector<SitePermission>> permissions_;  // of each store
  // Of stores and hosts, that the user accepted until Sill closes.
  std::set<std::tuple<std::wstring, std::wstring, std::wstring>> certificates_;
  TabId pick_tab_ = kNoTab;  // whose control is being chosen from
  long long pick_context_ = 0;
  int pick_turn_ = 0;
  std::wstring pick_origin_;  // of a sign-in
  TabId held_tab_ = kNoTab;   // whose keys are kept
  uint32_t next_question_ = 1;
  uint32_t next_closing_ = 1;
  HWND parent_ = nullptr;
  TabHostDelegate* delegate_ = nullptr;
  COLORREF background_ = RGB(255, 255, 255);
  RECT bounds_{};
  ThemeChoice scheme_ = ThemeChoice::kSystem;
  int corners_ = 0;
  bool link_last_ = false;
  bool count_blocked_ = false;
  bool engine_fill_ = true;
  TabId find_tab_ = kNoTab;
  TabId tools_tab_ = kNoTab;
  HWND tools_window_ = nullptr;  // holds them, so that they are not taken for a page
  int tools_width_ = 0;          // 0 for the usual part of the room
  int side_room_ = 0;            // of the side panel of an extension, at the right
  bool tools_allowed_ = true;
  bool tools_shown_ = false;
  std::optional<POINT> tools_inspect_;
  bool window_visible_ = true;
  uint64_t warm_until_ms_ = 0;
  uint32_t hidden_turn_ = 0;  // cancels the pending suspension of an earlier minimize
  uint32_t next_generation_ = 1;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
  // Declared before the pages, so the views are closed first.
  Environment environment_;
  Blocker blocker_;
  Extensions extensions_;
  ExtensionEvents extension_events_;
  std::map<TabId, Page> pages_;
  std::unique_ptr<DevTools> tools_;
  std::shared_ptr<int> tools_turn_;  // expires when they are closed before they came
};

}  // namespace sill
