#include "engine/cef/engine_controller.h"

#include <utility>

#include "engine/cef/client.h"
#include "engine/cef/strings.h"
#include "include/cef_command_ids.h"
#include "include/cef_frame.h"
#include "include/cef_navigation_entry.h"

namespace sill {

Client::Client(EngineController* controller, std::function<void()> closed)
    : controller_(controller), closed_(std::move(closed)) {}

void Client::Detach() {
  controller_ = nullptr;
  if (browser_) browser_->GetHost()->CloseBrowser(true);
}

EngineEvents* Client::events(const CefRefPtr<CefBrowser>& browser) const {
  if (!controller_ || !browser_ || !browser->IsSame(browser_)) return nullptr;
  return controller_->events();
}

bool Client::OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString&,
                           const CefString&, cef_window_open_disposition_t, bool,
                           const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
                           CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) {
  return true;
}

bool Client::OnChromeCommand(CefRefPtr<CefBrowser>, int command_id, cef_window_open_disposition_t) {
  return command_id == IDC_DEV_TOOLS || command_id == IDC_DEV_TOOLS_INSPECT ||
         command_id == IDC_DEV_TOOLS_CONSOLE;
}

void Client::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  if (browser_) return;
  browser_ = browser;
  if (controller_) {
    controller_->Created();
  } else {
    browser_->GetHost()->CloseBrowser(true);  // its owner is gone
  }
}

// There is no DoClose: the default lets CEF send WM_DELETE_WINDOW to the browser's own window (a
// child of ours, never our top-level one), destroy it and go on to OnBeforeClose. Destroying that
// window here instead would leave the browser open for ever, as CEF does not watch for it.
void Client::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  if (!browser_ || !browser->IsSame(browser_)) return;
  browser_ = nullptr;
  const std::function<void()> closed = std::exchange(closed_, nullptr);
  if (closed) closed();
}

// Not called for the redirect of a navigation, so a navigation is told once.
bool Client::OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                            CefRefPtr<CefRequest>, bool, bool is_redirect) {
  if (!frame->IsMain() || is_redirect) return false;
  if (EngineEvents* const target = events(browser)) target->OnNavigating();
  return false;
}

void Client::OnLoadingStateChange(CefRefPtr<CefBrowser> browser, bool is_loading, bool can_go_back,
                                  bool can_go_forward) {
  if (EngineEvents* const target = events(browser)) {
    target->OnLoadingState(is_loading, can_go_back, can_go_forward);
  }
}

void Client::OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, TransitionType) {
  if (!frame->IsMain()) return;
  EngineEvents* const target = events(browser);
  if (!target) return;
  const CefRefPtr<CefNavigationEntry> entry = browser->GetHost()->GetVisibleNavigationEntry();
  target->OnLoadStart(FromCef(frame->GetURL()),
                      entry && entry->IsValid() ? FromCef(entry->GetTitle()) : std::wstring());
}

void Client::OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                       int http_status_code) {
  if (!frame->IsMain()) return;
  if (EngineEvents* const target = events(browser)) target->OnLoadEnd(http_status_code);
}

void Client::OnLoadError(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                         ErrorCode error_code, const CefString&, const CefString& failed_url) {
  if (!frame->IsMain()) return;
  if (EngineEvents* const target = events(browser)) {
    target->OnLoadError(static_cast<int>(error_code), FromCef(failed_url));
  }
}

void Client::OnAddressChange(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                             const CefString& url) {
  if (!frame->IsMain()) return;
  if (EngineEvents* const target = events(browser)) target->OnAddress(FromCef(url));
}

void Client::OnTitleChange(CefRefPtr<CefBrowser> browser, const CefString& title) {
  if (EngineEvents* const target = events(browser)) target->OnTitle(FromCef(title));
}

void Client::OnStatusMessage(CefRefPtr<CefBrowser> browser, const CefString& value) {
  if (EngineEvents* const target = events(browser)) target->OnStatus(FromCef(value));
}

void Client::OnGotFocus(CefRefPtr<CefBrowser> browser) {
  if (EngineEvents* const target = events(browser)) target->OnFocus();
}

// Without this, loading a page would take the keys from the address field when the page starts.
bool Client::OnSetFocus(CefRefPtr<CefBrowser>, FocusSource source) {
  return source == FOCUS_SOURCE_NAVIGATION;
}

struct EngineController::Impl {
  CefRefPtr<Client> client;
};

EngineController::EngineController(Hooks hooks)
    : hooks_(std::move(hooks)), impl_(std::make_unique<Impl>()) {
  impl_->client = new Client(this, hooks_.closed);
}

EngineController::~EngineController() {
  if (hooks_.destroyed) hooks_.destroyed(this);
  impl_->client->Detach();
}

bool EngineController::has_browser() const { return impl_->client->browser() != nullptr; }

void EngineController::Created() {
  if (hooks_.created) hooks_.created(this);
}

void EngineController::Close() {
  if (const CefRefPtr<CefBrowser> browser = impl_->client->browser()) {
    browser->GetHost()->CloseBrowser(true);
  }
}

CefRefPtr<CefBrowser> BrowserOf(const EngineController& controller) {
  return controller.impl().client->browser();
}

CefRefPtr<Client> ClientOf(const EngineController& controller) { return controller.impl().client; }

}  // namespace sill
