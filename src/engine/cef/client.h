// The handlers of one CEF browser, and the way from an EngineController to them.
#pragma once

#include <functional>

#include "engine/cef/engine_controller.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_command_handler.h"
#include "include/cef_request_handler.h"

namespace sill {

// Refcounted, so it may outlive the controller: it only reaches the controller through a pointer
// that is cleared at its destruction. All its callbacks run on the UI thread, as does everything
// that touches that pointer.
class Client final : public CefClient,
                     public CefLifeSpanHandler,
                     public CefLoadHandler,
                     public CefDisplayHandler,
                     public CefFocusHandler,
                     public CefRequestHandler,
                     public CefCommandHandler {
 public:
  // `closed` is told after OnBeforeClose, whether or not the controller is still there.
  Client(EngineController* controller, std::function<void()> closed);

  // The controller is gone: nothing more is told to it, and the browser is closed.
  void Detach();

  CefRefPtr<CefBrowser> browser() const { return browser_; }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefCommandHandler> GetCommandHandler() override { return this; }

  // Nothing opens a window of its own until step 5 brings tabs for popups: all are blocked.
  bool OnBeforePopup(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int popup_id,
                     const CefString& target_url, const CefString& target_frame_name,
                     cef_window_open_disposition_t target_disposition, bool user_gesture,
                     const CefPopupFeatures& popup_features, CefWindowInfo& window_info,
                     CefRefPtr<CefClient>& client, CefBrowserSettings& settings,
                     CefRefPtr<CefDictionaryValue>& extra_info,
                     bool* no_javascript_access) override;
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  // Chrome style only. The developer tools open a popup that inherits this client; they come back
  // with step 5.
  bool OnChromeCommand(CefRefPtr<CefBrowser> browser, int command_id,
                       cef_window_open_disposition_t disposition) override;

  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request, bool user_gesture, bool is_redirect) override;

  void OnLoadingStateChange(CefRefPtr<CefBrowser> browser, bool is_loading, bool can_go_back,
                            bool can_go_forward) override;
  void OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                   TransitionType transition_type) override;
  void OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                 int http_status_code) override;
  void OnLoadError(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, ErrorCode error_code,
                   const CefString& error_text, const CefString& failed_url) override;

  void OnAddressChange(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                       const CefString& url) override;
  void OnTitleChange(CefRefPtr<CefBrowser> browser, const CefString& title) override;
  void OnStatusMessage(CefRefPtr<CefBrowser> browser, const CefString& value) override;

  void OnGotFocus(CefRefPtr<CefBrowser> browser) override;
  // A navigation never takes the focus: whoever wants it there calls TabView::Focus.
  bool OnSetFocus(CefRefPtr<CefBrowser> browser, FocusSource source) override;

 private:
  // Null unless the controller is there and the browser is ours: a popup inherits the client.
  EngineEvents* events(const CefRefPtr<CefBrowser>& browser) const;

  EngineController* controller_;
  CefRefPtr<CefBrowser> browser_;
  std::function<void()> closed_;

  IMPLEMENT_REFCOUNTING(Client);
};

// The browser of a controller; null until it exists and once it is gone.
CefRefPtr<CefBrowser> BrowserOf(const EngineController& controller);
// What a controller is made of, to give to CefBrowserHost::CreateBrowserSync.
CefRefPtr<Client> ClientOf(const EngineController& controller);

}  // namespace sill
