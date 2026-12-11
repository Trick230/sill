// One live page: a WebView2 controller and the state needed to discard it safely.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/menu_item.h"
#include "core/page_problem.h"
#include "core/question.h"
#include "core/settings.h"
#include "core/tab_model.h"
#include "engine/com.h"
#include "engine/download_start.h"
#include "engine/engine_controller.h"
#include "engine/new_window_request.h"
#include "engine/page_notice.h"
#include "engine/page_pickers.h"
#include "engine/prompts.h"

namespace sill {

// Called on the UI thread, possibly from inside an engine callback: implementations must not
// destroy the view before returning.
class TabViewDelegate {
 public:
  virtual void OnViewTitle(TabId id, std::wstring title) = 0;
  virtual void OnViewUrl(TabId id, std::wstring url) = 0;
  // True when another address is loaded instead.
  virtual bool OnViewNavigating(TabId id, const std::wstring& url) = 0;
  // A script to run in the page before its own, or empty.
  virtual std::wstring OnViewScript(const std::wstring& url) = 0;
  virtual void OnViewLoading(TabId id) = 0;
  // The new document exists, or what stands in its place.
  virtual void OnViewContent(TabId id, std::wstring url, bool error) = 0;
  virtual void OnViewLoaded(TabId id, bool ok) = 0;
  virtual void OnViewMoved(TabId id) = 0;  // to another address of the same document
  virtual void OnViewDownload(TabId id, DownloadStart& start) = 0;
  virtual void OnViewSound(TabId id, bool playing) = 0;
  virtual void OnViewHistory(TabId id) = 0;  // back or forward became possible or not
  virtual void OnViewIcon(TabId id, const std::string& png) = 0;
  virtual void OnViewNewWindow(TabId opener, NewWindowRequest& request) = 0;
  virtual void OnViewCloseRequested(TabId id) = 0;
  virtual void OnViewProcessGone(TabId id, bool whole_browser) = 0;
  virtual void OnViewFullscreen(TabId id, bool on) = 0;
  // The page wants a menu, at a point of its own window. `done` has to be called, with the row that
  // was chosen or with nothing.
  virtual void OnViewMenu(TabId id, std::vector<MenuItem> items, POINT point,
                          std::function<void(std::optional<int>)> done) = 0;
  virtual void OnViewInspect(TabId id, POINT point) = 0;         // in pixels of the page
  virtual void OnViewFound(TabId id, int index, int count) = 0;  // the index is from 1
  // Has to be answered, or taken back.
  virtual void OnViewAsk(TabId id, Question question, QuestionDone done) = 0;
  virtual void OnViewPermission(TabId id) = 0;              // was given or refused
  virtual void OnViewOutside(const std::wstring& uri) = 0;  // the user lets it open elsewhere
  virtual void OnViewProblem(TabId id, std::optional<PageProblem> problem) = 0;
  // True when the user took the risk of this certificate, for this host.
  virtual bool OnViewCertificate(TabId id, const std::wstring& host, const std::wstring& pem) = 0;
  virtual void OnViewPick(TabId id, long long context, PickRequest request) = 0;
  virtual void OnViewPickClosed(TabId id) = 0;
  // A document of this origin can be told to leave sign-ins to Sill.
  virtual void OnViewHere(TabId id, long long context, const std::wstring& origin) = 0;
  virtual void OnViewEntered(TabId id, const std::wstring& origin, const std::wstring& user,
                             const std::wstring& password) = 0;
  virtual void OnViewHeldKey(TabId id, const std::wstring& key) = 0;
  virtual void OnViewStatus(TabId id, std::wstring text) = 0;  // the link under the pointer
  virtual void OnViewZoom(TabId id, double factor) = 0;        // by the user
  virtual void OnViewNotice(TabId id, std::shared_ptr<PageNotice> notice, std::wstring origin) = 0;
  // True when the key is a Sill shortcut and the page must not see it.
  virtual bool OnViewKey(UINT virtual_key, bool repeated) = 0;
  virtual void OnViewFocused() = 0;  // the page took the keyboard, as a click on it does

 protected:
  ~TabViewDelegate() = default;
};

struct ProbeResult {
  bool safe = false;  // nothing typed and not sent
  double scroll_y = 0;
};

class TabView {
 public:
  TabView(TabId id, std::unique_ptr<EngineController> controller, TabViewDelegate* delegate,
          COLORREF background);
  ~TabView();
  TabView(const TabView&) = delete;
  TabView& operator=(const TabView&) = delete;

  // False when the controller came without a usable page.
  bool valid() const { return static_cast<bool>(view_); }
  ICoreWebView2* core() const { return view_.get(); }
  // Of the profile, which every page of the store shares.
  void SetColorScheme(ThemeChoice choice);

  void Navigate(const std::wstring& url);
  void Reload();
  // Closes it, unless it asks not to be left and the user stays.
  void AskToClose();
  // Whether the page, or a frame of it, would ask not to be left.
  void AskUnsaved(std::function<void(bool)> answer);
  PagePickers& pickers() { return *pickers_; }
  void SetMuted(bool muted);
  void SetZoom(double factor);
  // As the user set it with the wheel, also for the pages that come next.
  void KeepZoom() { controller_->put_ZoomFactor(zoom_); }
  double zoom() const { return zoom_; }
  // Of the certificate that was refused, when it was.
  const std::wstring& bad_certificate() const { return bad_certificate_; }
  const std::wstring& bad_certificate_host() const { return bad_certificate_host_; }
  std::wstring Source() const;
  std::wstring SourceSite() const;  // the host of what is there, with the port
  void GoBack() {
    Resume();
    view_->GoBack();
  }
  void GoForward() {
    Resume();
    view_->GoForward();
  }
  bool CanGoBack() const;
  bool CanGoForward() const;
  void ScrollTo(double y);
  void Run(const std::wstring& script) { view_->ExecuteScript(script.c_str(), nullptr); }
  // The largest video of the page floats over the other windows, or comes back when one does.
  void ToggleFloatingVideo();
  // Only the text of the article, in a view of its own over the page, or the page again.
  void ToggleReadingView(bool dark);
  // The list of downloads of the engine, which else is closed as it opens.
  bool ShowEngineDownloads(bool show);
  // To another window, whose host is told from now on.
  void MoveTo(TabViewDelegate* delegate, HWND parent);
  void Show(const RECT& bounds);
  void Hide();
  void SetBounds(const RECT& bounds);
  void Focus();
  void NotifyMoved();
  void Suspend();

  bool visible() const { return visible_; }
  bool suspended() const { return suspended_; }
  // Closing this page now would lose something the user is doing.
  bool IsBusy() const;

  // Looks for the text, or for the next place of the same one. No bar of the engine is shown.
  void Find(const std::wstring& text, bool forward);
  void StopFind();

  // Asks the page and its frames whether it can be discarded.
  // Never called back if the view is destroyed.
  void Probe(std::function<void(ProbeResult)> callback);

  void RefreshScript();         // for the page that is there, or on its way
  void SetEngineFill(bool on);  // of addresses and of what was typed before
  // Counts from now on the requests that blocking stops, as the process of the page sees them:
  // frames of other sites are not in it.
  void CountBlocked();
  // Unless `turn_off` is false, the requests are no longer followed: the developer tools may need
  // them.
  void StopCounting(bool turn_off);
  uint32_t blocked() const { return blocked_; }  // since the page started

 private:
  void ListenToRequests();
  void Resume();
  // Run in each document that comes, before the scripts of the page.
  void SetPageScript(std::wstring script);
  void SetCanvasColor(COLORREF color);
  void ConfigureSettings();
  void Subscribe();
  void SubscribePage();
  void SubscribeDownloads();
  void SubscribeFrames();
  ComPtr<ICoreWebView2Find> Finder();
  void SubscribeMenu();
  POINT InPage(POINT point) const;
  void SubscribeIcon();
  // Asks the page, as the engine only gives the icon at the size of its own tabs.
  void AskForIcon(const std::wstring& uri, const std::wstring& host);
  void TakeSmallIcon();
  std::wstring SourceHost() const;
  void SubscribeSound();
  void SubscribeProblems();
  void SubscribeSigns();
  void OnLoaded(ICoreWebView2NavigationCompletedEventArgs* args);

  // Every frame of the page, nested ones included.
  using FrameList = std::vector<ComPtr<ICoreWebView2Frame2>>;
  static void TrackFrame(const std::shared_ptr<FrameList>& frames, ICoreWebView2Frame* frame);

  TabId id_;
  ComPtr<ICoreWebView2Controller> controller_;
  ComPtr<ICoreWebView2> view_;
  TabViewDelegate* delegate_;
  // Expires with the view, so late asynchronous results can be ignored.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
  std::shared_ptr<int> downloads_ = std::make_shared<int>(0);
  std::shared_ptr<FrameList> frames_ = std::make_shared<FrameList>();
  std::wstring page_script_;     // registered, or on its way
  std::wstring page_script_id_;  // once it is
  uint32_t page_script_turn_ = 0;
  ComPtr<ICoreWebView2Find> find_;  // once it was used
  std::wstring find_text_;          // what is being looked for, or nothing
  std::wstring icon_uri_;           // the last that was asked for, and whose it is
  std::wstring icon_host_;
  std::wstring bad_certificate_;
  std::wstring bad_certificate_host_;
  std::wstring loading_uri_;
  bool engine_list_ = false;  // its list of downloads may be seen
  bool navigating_ = false;
  COREWEBVIEW2_WEB_ERROR_STATUS certificate_status_{};
  bool error_page_ = false;      // what is there instead of the page
  UINT64 shown_navigation_ = 0;  // that brought what is there
  double zoom_ = 1;
  std::unique_ptr<Prompts> prompts_;
  std::unique_ptr<PagePickers> pickers_;
  COLORREF canvas_color_ = CLR_INVALID;
  bool visible_ = false;
  bool suspended_ = false;
  bool suspending_ = false;
  bool capture_granted_ = false;
  bool has_request_body_ = false;
  bool counting_ = false;
  bool subscribed_ = false;  // to the requests that failed
  uint32_t blocked_ = 0;
};

}  // namespace sill
