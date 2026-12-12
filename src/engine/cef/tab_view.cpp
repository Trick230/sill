#include "engine/cef/tab_view.h"

#include <algorithm>
#include <utility>

#include "engine/cef/client.h"
#include "engine/cef/engine_controller.h"
#include "engine/cef/strings.h"
#include "include/cef_frame.h"
#include "include/internal/cef_types_linux.h"

// Last: Xlib defines macros with common names.
#include <X11/Xlib.h>

namespace sill {
namespace {

// The window of the browser, 0 when there is none.
CefWindowHandle WindowOf(const CefRefPtr<CefBrowser>& browser) {
  return browser ? browser->GetHost()->GetWindowHandle() : kNullWindowHandle;
}

}  // namespace

TabView::TabView(TabId id, std::unique_ptr<EngineController> controller, TabViewDelegate* delegate)
    : id_(id), controller_(std::move(controller)), delegate_(delegate) {
  if (controller_) controller_->SetEvents(this);
}

TabView::~TabView() {
  // The controller closes the browser as it goes; what the browser says meanwhile is not told.
  if (controller_) controller_->SetEvents(nullptr);
}

bool TabView::valid() const { return controller_ && controller_->has_browser(); }

void TabView::Navigate(const std::wstring& url) {
  const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_);
  if (!browser) return;
  navigated_ = true;
  browser->GetMainFrame()->LoadURL(ToCef(url));
}

void TabView::Reload() {
  if (const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_)) browser->Reload();
}

void TabView::GoBack() {
  if (const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_)) browser->GoBack();
}

void TabView::GoForward() {
  if (const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_)) browser->GoForward();
}

bool TabView::CanGoBack() const {
  const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_);
  return browser && browser->CanGoBack();
}

bool TabView::CanGoForward() const {
  const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_);
  return browser && browser->CanGoForward();
}

std::wstring TabView::Source() const {
  const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_);
  return browser ? FromCef(browser->GetMainFrame()->GetURL()) : std::wstring();
}

void TabView::Show(const Rect& bounds) {
  SetBounds(bounds);
  // No WasHidden: CEF only uses it when it draws the page itself, and this one has a window.
  if (const CefWindowHandle window = WindowOf(BrowserOf(*controller_))) {
    Display* const display = cef_get_xdisplay();
    XMapWindow(display, window);
    XFlush(display);
  }
  visible_ = true;
}

void TabView::Hide() {
  if (const CefWindowHandle window = WindowOf(BrowserOf(*controller_))) {
    Display* const display = cef_get_xdisplay();
    XUnmapWindow(display, window);
    XFlush(display);
  }
  visible_ = false;
}

void TabView::SetBounds(const Rect& bounds) {
  const CefWindowHandle window = WindowOf(BrowserOf(*controller_));
  if (!window) return;
  Display* const display = cef_get_xdisplay();
  XMoveResizeWindow(display, window, bounds.left, bounds.top,
                    static_cast<unsigned>(std::max(bounds.width(), 1)),
                    static_cast<unsigned>(std::max(bounds.height(), 1)));
  XFlush(display);
}

void TabView::Focus() {
  if (const CefRefPtr<CefBrowser> browser = BrowserOf(*controller_)) {
    browser->GetHost()->SetFocus(true);
  }
}

void TabView::TellUrl(const std::wstring& url) {
  if (url == url_) return;
  url_ = url;
  delegate_->OnViewUrl(id_, url);
}

void TabView::TellLoading() {
  told_ = true;
  delegate_->OnViewLoading(id_);
}

void TabView::TellLoaded(bool ok) {
  told_ = false;
  delegate_->OnViewLoaded(id_, ok);
}

void TabView::OnNavigating() {
  if (!navigated_) return;
  content_ = false;
  TellLoading();
}

void TabView::OnTitle(const std::wstring& title) {
  if (navigated_) delegate_->OnViewTitle(id_, title);
}

void TabView::OnAddress(const std::wstring& url) {
  if (navigated_) TellUrl(url);
}

// Loading here is that of any frame, so it does not start anything. Its end is the end of a load
// that neither finished nor failed: a download, or one that was stopped.
void TabView::OnLoadingState(bool loading, bool can_go_back, bool can_go_forward) {
  if (can_go_back != can_go_back_ || can_go_forward != can_go_forward_) {
    can_go_back_ = can_go_back;
    can_go_forward_ = can_go_forward;
    delegate_->OnViewHistory(id_);
  }
  if (!loading && told_) TellLoaded(false);
}

void TabView::OnLoadStart(const std::wstring& url, const std::wstring& title) {
  if (!navigated_) return;
  // Not every document is announced by OnNavigating: one kept whole for going back may not be.
  if (!told_) TellLoading();
  content_ = true;
  // OnAddress may only come after OnLoadEnd, and OnTitle only for a title the history does not
  // have.
  TellUrl(url);
  delegate_->OnViewTitle(id_, title.empty() ? url : title);
  delegate_->OnViewContent(id_, url, false);
}

// The page that is leaving may still end its own load while the next one is awaited, and an error
// page ends one that was told already.
void TabView::OnLoadEnd(int http_status) {
  if (told_ && content_) TellLoaded(http_status < 400);
}

// What is cancelled (a download, a page that another one replaced) leaves the page there and is
// told by OnLoadingState, if nothing else comes. For an error page this is the only call.
void TabView::OnLoadError(int code, const std::wstring& failed_url) {
  if (!navigated_) return;
  if (told_ && content_) {  // cut short after the page came, which stays
    TellLoaded(false);
    return;
  }
  if (code == ERR_ABORTED) return;
  if (!told_) TellLoading();
  content_ = false;
  TellUrl(failed_url);
  delegate_->OnViewTitle(id_, failed_url);
  delegate_->OnViewContent(id_, failed_url, true);
  TellLoaded(false);
}

void TabView::OnStatus(const std::wstring& text) { delegate_->OnViewStatus(id_, text); }

void TabView::OnFocus() { delegate_->OnViewFocused(); }

}  // namespace sill
