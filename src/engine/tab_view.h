// One live page: a WebView2 controller and the state needed to discard it safely.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/menu_item.h"
#include "core/tab_model.h"
#include "engine/com.h"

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
  virtual void OnViewContent(TabId id, std::wstring url) = 0;  // the new document exists
  virtual void OnViewLoaded(TabId id, bool ok) = 0;
  virtual void OnViewMoved(TabId id) = 0;  // to another address of the same document
  virtual void OnViewDownload(ICoreWebView2DownloadStartingEventArgs* args) = 0;
  virtual void OnViewSound() = 0;            // the page started to play
  virtual void OnViewHistory(TabId id) = 0;  // back or forward became possible or not
  virtual void OnViewIcon(TabId id, const std::string& png) = 0;
  virtual void OnViewNewWindow(TabId opener, ICoreWebView2NewWindowRequestedEventArgs* args) = 0;
  virtual void OnViewCloseRequested(TabId id) = 0;
  virtual void OnViewProcessGone(TabId id, bool whole_browser) = 0;
  virtual void OnViewFullscreen(TabId id, bool on) = 0;
  // The page wants a menu, at a point of its own window. `done` has to be called, with the row that
  // was chosen or with nothing.
  virtual void OnViewMenu(TabId id, std::vector<MenuItem> items, POINT point,
                          std::function<void(std::optional<int>)> done) = 0;
  virtual void OnViewInspect(TabId id, POINT point) = 0;         // in pixels of the page
  virtual void OnViewFound(TabId id, int index, int count) = 0;  // the index is from 1
  // True when the key is a Sill shortcut and the page must not see it.
  virtual bool OnViewKey(UINT virtual_key, bool repeated) = 0;

 protected:
  ~TabViewDelegate() = default;
};

struct ProbeResult {
  bool safe = false;  // nothing typed and not sent
  double scroll_y = 0;
};

class TabView {
 public:
  TabView(TabId id, ComPtr<ICoreWebView2Controller> controller, TabViewDelegate* delegate,
          COLORREF background);
  ~TabView();
  TabView(const TabView&) = delete;
  TabView& operator=(const TabView&) = delete;

  // False when the controller came without a usable page.
  bool valid() const { return static_cast<bool>(view_); }
  ICoreWebView2* core() const { return view_.get(); }

  void Navigate(const std::wstring& url);
  void Reload();
  void GoBack() { view_->GoBack(); }
  void GoForward() { view_->GoForward(); }
  bool CanGoBack() const;
  bool CanGoForward() const;
  void ScrollTo(double y);
  void Run(const std::wstring& script) { view_->ExecuteScript(script.c_str(), nullptr); }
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

 private:
  void Resume();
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
  COLORREF canvas_color_ = CLR_INVALID;
  bool visible_ = false;
  bool suspended_ = false;
  bool suspending_ = false;
  bool capture_granted_ = false;
  bool has_request_body_ = false;
};

}  // namespace sill
