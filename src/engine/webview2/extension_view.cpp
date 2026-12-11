#include "engine/extension_view.h"

#include <utility>

#include "engine/webview2/engine_controller.h"
#include "engine/webview2/extension_view.h"

namespace sill {

struct ExtensionView::Impl {
  ComPtr<ICoreWebView2Controller> controller;
  ComPtr<ICoreWebView2> view;
  ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
  EventRegistrationToken attached{};
};

ExtensionView::ExtensionView(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

ExtensionView::~ExtensionView() {
  if (impl_->receiver) impl_->receiver->remove_DevToolsProtocolEventReceived(impl_->attached);
  impl_->receiver.Reset();
  impl_->view.Reset();
  impl_->controller->Close();
}

void ExtensionView::HideEngineUi() {
  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(impl_->view->get_Settings(settings.Out()))) {
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
  }
}

void ExtensionView::SetVisible(bool visible) {
  impl_->controller->put_IsVisible(visible ? TRUE : FALSE);
}

void ExtensionView::SetBounds(int x, int y, int width, int height) {
  impl_->controller->put_Bounds({x, y, x + width, y + height});
}

void ExtensionView::Focus() {
  impl_->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void ExtensionView::Navigate(const std::wstring& url) { impl_->view->Navigate(url.c_str()); }

void ExtensionView::RunScript(const std::wstring& script, Answer done) {
  impl_->view->ExecuteScript(
      script.c_str(),
      SILL_CALLBACK(ExecuteScriptCompletedHandler, [done = std::move(done)](HRESULT status,
                                                                            LPCWSTR json) {
        if (!done) return;
        if (FAILED(status) || !json) {
          done(std::nullopt);
          return;
        }
        done(std::wstring(json));
      }).get());
}

void ExtensionView::Call(const std::wstring& method, const std::wstring& params, Answer done) {
  if (!done) {
    impl_->view->CallDevToolsProtocolMethod(method.c_str(), params.c_str(), nullptr);
    return;
  }
  impl_->view->CallDevToolsProtocolMethod(
      method.c_str(), params.c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [done = std::move(done)](
                                                                    HRESULT status, LPCWSTR json) {
        if (FAILED(status) || !json) {
          done(std::nullopt);
          return;
        }
        done(std::wstring(json));
      }).get());
}

void ExtensionView::CallInSession(const std::wstring& session, const std::wstring& method,
                                  const std::wstring& params, Answer done) {
  const auto view11 = SILL_AS(impl_->view, ICoreWebView2_11);
  if (!view11) {
    if (done) done(std::nullopt);
    return;
  }
  view11->CallDevToolsProtocolMethodForSession(
      session.c_str(), method.c_str(), params.c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [done = std::move(done)](
                                                                    HRESULT status, LPCWSTR json) {
        if (!done) return;
        if (FAILED(status) || !json) {
          done(std::nullopt);
          return;
        }
        done(std::wstring(json));
      }).get());
}

std::unique_ptr<ExtensionView> MakeExtensionViewOf(std::unique_ptr<EngineController> engine,
                                                   ExtensionView::Events events) {
  auto impl = std::make_unique<ExtensionView::Impl>();
  impl->controller = engine->Take();
  ICoreWebView2Controller* const controller = impl->controller.get();
  if (FAILED(controller->get_CoreWebView2(impl->view.Out()))) {
    controller->Close();
    return nullptr;
  }
  const auto heard = std::make_shared<const ExtensionView::Events>(std::move(events));
  ICoreWebView2* view = impl->view.get();
  EventRegistrationToken token{};
  if (heard->on_attached) {
    if (FAILED(view->GetDevToolsProtocolEventReceiver(L"Target.attachedToTarget",
                                                      impl->receiver.Out()))) {
      controller->Close();
      return nullptr;
    }
    impl->receiver->add_DevToolsProtocolEventReceived(
        SILL_CALLBACK(
            DevToolsProtocolEventReceivedEventHandler,
            [heard](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
              CoString json;
              if (SUCCEEDED(args->get_ParameterObjectAsJson(json.Out()))) {
                heard->on_attached(json.c_str());
              }
            })
            .get(),
        &impl->attached);
  }
  if (heard->on_loaded) {
    view->add_NavigationCompleted(
        SILL_CALLBACK(NavigationCompletedEventHandler,
                      [heard](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) {
                        heard->on_loaded();
                      })
            .get(),
        &token);
  }
  if (heard->on_navigating) {
    view->add_NavigationStarting(
        SILL_CALLBACK(NavigationStartingEventHandler,
                      [heard](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                        CoString to;
                        if (FAILED(args->get_Uri(to.Out()))) return;
                        if (!heard->on_navigating(to.c_str())) args->put_Cancel(TRUE);
                      })
            .get(),
        &token);
  }
  view->add_NewWindowRequested(
      SILL_CALLBACK(NewWindowRequestedEventHandler,
                    [heard](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                      CoString to;
                      args->put_Handled(TRUE);
                      if (FAILED(args->get_Uri(to.Out()))) return;
                      if (heard->on_new_window) heard->on_new_window(to.c_str());
                    })
          .get(),
      &token);
  if (heard->on_title) {
    view->add_DocumentTitleChanged(
        SILL_CALLBACK(DocumentTitleChangedEventHandler,
                      [heard](ICoreWebView2* sender, IUnknown*) {
                        CoString title;
                        if (SUCCEEDED(sender->get_DocumentTitle(title.Out()))) {
                          heard->on_title(title.c_str());
                        }
                      })
            .get(),
        &token);
  }
  if (heard->on_close) {
    view->add_WindowCloseRequested(
        SILL_CALLBACK(WindowCloseRequestedEventHandler,
                      [heard](ICoreWebView2*, IUnknown*) { heard->on_close(); })
            .get(),
        &token);
  }
  if (heard->on_escape) {
    controller->add_AcceleratorKeyPressed(
        SILL_CALLBACK(
            AcceleratorKeyPressedEventHandler,
            [heard](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
              UINT key = 0;
              COREWEBVIEW2_KEY_EVENT_KIND kind{};
              args->get_VirtualKey(&key);
              args->get_KeyEventKind(&kind);
              if (key != VK_ESCAPE || kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return;
              args->put_Handled(TRUE);
              heard->on_escape();
            })
            .get(),
        &token);
  }
  return std::make_unique<ExtensionView>(std::move(impl));
}

}  // namespace sill
