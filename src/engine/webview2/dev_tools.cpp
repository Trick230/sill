#include "engine/webview2/dev_tools.h"

#include <algorithm>
#include <cmath>

#include "core/json_text.h"
#include "engine/webview2/engine_controller.h"
#include "engine/webview2/protocol_events.h"
#include "engine/webview2/tab_view.h"

namespace sill {
namespace {

constexpr wchar_t kAddress[] = L"devtools://devtools/bundled/devtools_app.html?ws=sill/page";
constexpr std::wstring_view kOrigin = L"devtools://devtools/";
constexpr wchar_t kBinding[] = L"sillSend";

// Runs before the scripts of the tools. They think they talk to the page through a socket.
constexpr wchar_t kBridge[] =
    LR"js((() => {
  const sockets = [];
  window.WebSocket = class {
    constructor() {
      this.readyState = 0;
      sockets.push(this);
      setTimeout(() => { this.readyState = 1; this.onopen?.({}); }, 0);
    }
    send(text) {
      const { id, sessionId, method, params } = JSON.parse(text);
      sillSend([id, sessionId || '', method, JSON.stringify(params || {})].join('\n'));
    }
    close() { this.readyState = 3; this.onclose?.({}); }
  };
  const give = (message) => {
    const data = JSON.stringify(message);
    for (const socket of sockets) socket.onmessage?.({ data });
  };
  window.sillReply = (id, session, ok, value) => {
    const message = ok ? { id, result: value }
                       : { id, error: value?.error || { code: -32000, message: 'Failed' } };
    if (session) message.sessionId = session;
    give(message);
  };
  window.sillEvent = (method, session, params) => {
    const message = { method, params };
    if (session) message.sessionId = session;
    give(message);
  };
  // In the language of Sill, and not in that of the sites.
  Object.defineProperty(navigator, 'language', { get: () => 'en-US' });
  Object.defineProperty(navigator, 'languages', { get: () => ['en-US', 'en'] });
  // Not seen until it is as it should be, or takes too long.
  const look = (how) => document.documentElement?.style.setProperty('visibility', how);
  let shown = false;
  const show = () => { shown = true; look('visible'); };
  const hide = () => { if (!shown) look('hidden'); };
  hide();
  addEventListener('DOMContentLoaded', hide);
  setTimeout(show, 2500);
  // The panel of the last time, or the elements, and no page of news.
  let wanted = 'elements';
  let touched = false;
  try { wanted = JSON.parse(localStorage.getItem('panel-selected-tab')) || wanted; } catch {}
  if (wanted === 'welcome') wanted = 'elements';
  addEventListener('pointerdown', () => { touched = true; }, true);
  window.sillShow = async (panel) => {
    const { ViewManager, InspectorView } = await import('./ui/legacy/legacy.js');
    const { Settings } = await import('./core/common/common.js');
    try { Settings.Settings.instance().moduleSetting('welcome.show-welcome-tab').set(false); } catch {}
    for (const wait of [0, 300, 1000]) {
      await new Promise((done) => setTimeout(done, wait));
      if (panel && !touched) await ViewManager.ViewManager.instance().showView(wanted);
      try { InspectorView.InspectorView.instance().tabbedPane.closeTab('welcome'); } catch {}
      show();
    }
  };
})())js";

// What the tools turned on in the page, which shares its session with Sill.
constexpr const wchar_t* kTurnOff[] = {
    L"Debugger.disable",  L"Overlay.disable",       L"CSS.disable",
    L"DOM.disable",       L"Network.disable",       L"Log.disable",
    L"Profiler.disable",  L"Animation.disable",     L"Audits.disable",
    L"Autofill.disable",  L"ServiceWorker.disable", L"Inspector.disable",
    L"Fetch.disable",     L"DOMStorage.disable",    L"HeapProfiler.disable",
    L"LayerTree.disable", L"Accessibility.disable", L"Performance.disable",
    L"Runtime.disable",   L"Page.disable",
};

// What they may have changed, as it was.
struct Undo {
  const wchar_t* method;
  const wchar_t* parameters;
};
constexpr Undo kUndo[] = {
    {L"Target.setAutoAttach", L"{\"autoAttach\":false,\"waitForDebuggerOnStart\":false}"},
    {L"Emulation.setScriptExecutionDisabled", L"{\"value\":false}"},
    {L"Emulation.setUserAgentOverride", L"{\"userAgent\":\"\"}"},
    {L"Emulation.setTouchEmulationEnabled", L"{\"enabled\":false}"},
    {L"Emulation.setEmitTouchEventsForMouse", L"{\"enabled\":false}"},
    {L"Emulation.clearDeviceMetricsOverride", L"{}"},
    {L"Emulation.clearGeolocationOverride", L"{}"},
    {L"Emulation.clearIdleOverride", L"{}"},
    {L"Emulation.setTimezoneOverride", L"{\"timezoneId\":\"\"}"},
    {L"Emulation.setLocaleOverride", L"{}"},
    {L"Emulation.setCPUThrottlingRate", L"{\"rate\":1}"},
    {L"Emulation.setFocusEmulationEnabled", L"{\"enabled\":false}"},
    {L"Emulation.setEmulatedVisionDeficiency", L"{\"type\":\"none\"}"},
    {L"Emulation.setEmulatedMedia", L"{\"media\":\"\",\"features\":[]}"},
    {L"Emulation.setAutoDarkModeOverride", L"{}"},
    {L"Emulation.setDefaultBackgroundColorOverride", L"{}"},
    {L"Emulation.setDocumentCookieDisabled", L"{\"disabled\":false}"},
    {L"DeviceOrientation.clearDeviceOrientationOverride", L"{}"},
    {L"Network.setCacheDisabled", L"{\"cacheDisabled\":false}"},
    {L"Network.setBypassServiceWorker", L"{\"bypass\":false}"},
    {L"Network.setBlockedURLs", L"{\"urls\":[]}"},
    {L"Network.setExtraHTTPHeaders", L"{\"headers\":{}}"},
    {L"Network.emulateNetworkConditions",
     L"{\"offline\":false,\"latency\":0,\"downloadThroughput\":-1,\"uploadThroughput\":-1}"},
    {L"Page.setBypassCSP", L"{\"enabled\":false}"},
    {L"Page.setWebLifecycleState", L"{\"state\":\"active\"}"},
};

}  // namespace

DevTools::DevTools(std::unique_ptr<EngineController> controller, TabView& page, Callbacks callbacks)
    : controller_(controller->Take()),
      page_(ComPtr<ICoreWebView2>::Share(page.core())),
      callbacks_(std::move(callbacks)) {
  if (FAILED(controller_->get_CoreWebView2(tools_.Out()))) return;
  const std::weak_ptr<int> alive = alive_;
  EventRegistrationToken token;
  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(tools_->get_Settings(settings.Out()))) settings->put_AreDevToolsEnabled(FALSE);
  // No other page may come here: it would have the bridge.
  tools_->add_NavigationStarting(
      SILL_CALLBACK(NavigationStartingEventHandler,
                    [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                      CoString url;
                      if (FAILED(args->get_Uri(url.Out())) ||
                          !std::wstring_view(url.c_str()).starts_with(kOrigin)) {
                        args->put_Cancel(TRUE);
                      }
                    })
          .get(),
      &token);
  controller_->add_AcceleratorKeyPressed(
      SILL_CALLBACK(AcceleratorKeyPressedEventHandler,
                    [this, alive](ICoreWebView2Controller*,
                                  ICoreWebView2AcceleratorKeyPressedEventArgs* args) {
                      COREWEBVIEW2_KEY_EVENT_KIND kind{};
                      args->get_KeyEventKind(&kind);
                      if (alive.expired() || kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return;
                      UINT key = 0;
                      COREWEBVIEW2_PHYSICAL_KEY_STATUS status{};
                      args->get_VirtualKey(&key);
                      args->get_PhysicalKeyStatus(&status);
                      if (callbacks_.on_key(key, status.WasKeyDown != FALSE))
                        args->put_Handled(TRUE);
                    })
          .get(),
      &token);
  tools_->add_NewWindowRequested(
      SILL_CALLBACK(NewWindowRequestedEventHandler,
                    [this, alive](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                      CoString url;
                      args->put_Handled(TRUE);
                      if (!alive.expired() && SUCCEEDED(args->get_Uri(url.Out()))) {
                        callbacks_.on_open(url.c_str());
                      }
                    })
          .get(),
      &token);
  Receiver receiver;
  if (SUCCEEDED(
          tools_->GetDevToolsProtocolEventReceiver(L"Runtime.bindingCalled", receiver.Out()))) {
    receiver->add_DevToolsProtocolEventReceived(
        SILL_CALLBACK(DevToolsProtocolEventReceivedEventHandler,
                      [this, alive](ICoreWebView2*,
                                    ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
                        CoString json;
                        if (alive.expired() ||
                            FAILED(args->get_ParameterObjectAsJson(json.Out()))) {
                          return;
                        }
                        if (JsonStringValue(json.c_str(), L"name") == kBinding) {
                          OnMessage(JsonStringValue(json.c_str(), L"payload"));
                        }
                      })
            .get(),
        &token);
  }
  Listen();
  Start();
}

DevTools::~DevTools() {
  alive_.reset();
  for (auto& [receiver, token] : events_) receiver->remove_DevToolsProtocolEventReceived(token);
  const auto tell = [this](const wchar_t* method, const std::wstring& parameters) {
    page_->CallDevToolsProtocolMethod(method, parameters.c_str(), nullptr);
  };
  for (const std::wstring& script : scripts_) {
    tell(L"Page.removeScriptToEvaluateOnNewDocument",
         L"{\"identifier\":" + ToJsonString(script) + L"}");
  }
  for (const Undo& undo : kUndo) tell(undo.method, undo.parameters);
  for (const wchar_t* method : kTurnOff) tell(method, L"{}");
  controller_->Close();
}

void DevTools::Listen() {
  const std::weak_ptr<int> alive = alive_;
  for (const wchar_t* name : kProtocolEvents) {
    Receiver receiver;
    EventRegistrationToken token;
    if (FAILED(page_->GetDevToolsProtocolEventReceiver(name, receiver.Out())) ||
        FAILED(receiver->add_DevToolsProtocolEventReceived(
            SILL_CALLBACK(
                DevToolsProtocolEventReceivedEventHandler,
                [this, alive, name](ICoreWebView2*,
                                    ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
                  CoString json;
                  CoString session;
                  if (alive.expired() || FAILED(args->get_ParameterObjectAsJson(json.Out()))) {
                    return;
                  }
                  const auto args2 = SILL_AS(
                      ComPtr<ICoreWebView2DevToolsProtocolEventReceivedEventArgs>::Share(args),
                      ICoreWebView2DevToolsProtocolEventReceivedEventArgs2);
                  if (args2) args2->get_SessionId(session.Out());
                  RunInTools(L"sillEvent(\"" + std::wstring(name) + L"\"," +
                             ToJsonString(session.c_str() ? session.c_str() : L"") + L',' +
                             json.c_str() + L')');
                })
                .get(),
            &token))) {
      continue;
    }
    events_.emplace_back(std::move(receiver), token);
  }
}

void DevTools::Start() {
  // The usual way to run a script first does not reach the pages of the engine itself.
  tools_->CallDevToolsProtocolMethod(L"Runtime.enable", L"{}", nullptr);
  tools_->CallDevToolsProtocolMethod(L"Page.enable", L"{}", nullptr);
  tools_->CallDevToolsProtocolMethod(
      L"Runtime.addBinding", (L"{\"name\":\"" + std::wstring(kBinding) + L"\"}").c_str(), nullptr);
  tools_->CallDevToolsProtocolMethod(
      L"Page.addScriptToEvaluateOnNewDocument",
      (L"{\"source\":" + ToJsonString(kBridge) + L'}').c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this, alive = std::weak_ptr<int>(
                                                                           alive_)](HRESULT,
                                                                                    LPCWSTR) {
        if (!alive.expired()) tools_->Navigate(kAddress);
      }).get());
}

void DevTools::OnMessage(const std::wstring& message) {
  // The number, the session, the method and its parameters, a line each.
  const size_t first = message.find(L'\n');
  const size_t second = first == std::wstring::npos ? first : message.find(L'\n', first + 1);
  const size_t third = second == std::wstring::npos ? second : message.find(L'\n', second + 1);
  if (third == std::wstring::npos) return;
  const std::wstring id = message.substr(0, first);
  if (id.empty() || id.find_first_not_of(L"0123456789") != std::wstring::npos) return;
  const std::wstring session = message.substr(first + 1, second - first - 1);
  const std::wstring method = message.substr(second + 1, third - second - 1);
  const std::wstring parameters = message.substr(third + 1);
  const auto done = SILL_CALLBACK(
      CallDevToolsProtocolMethodCompletedHandler, [this, alive = std::weak_ptr<int>(alive_), id,
                                                   session, method](HRESULT status, LPCWSTR json) {
        if (alive.expired()) return;
        const std::wstring answer = json && *json ? json : L"{}";
        if (SUCCEEDED(status) && method == L"Page.addScriptToEvaluateOnNewDocument") {
          scripts_.push_back(JsonStringValue(answer, L"identifier"));
        }
        Reply(id, session, SUCCEEDED(status), answer);
        if (method == L"DOM.getDocument") {
          if (!ready_)
            RunInTools(inspect_ ? L"sillShow(false).catch(() => {})"
                                : L"sillShow(true).catch(() => {})");
          ready_ = true;
          InspectNow();
        }
      });
  HRESULT result = E_NOINTERFACE;
  if (session.empty()) {
    result = page_->CallDevToolsProtocolMethod(method.c_str(), parameters.c_str(), done.get());
  } else if (const auto page11 = SILL_AS(page_, ICoreWebView2_11)) {
    result = page11->CallDevToolsProtocolMethodForSession(session.c_str(), method.c_str(),
                                                          parameters.c_str(), done.get());
  }
  if (FAILED(result)) Reply(id, session, false, L"{}");
}

void DevTools::Reply(const std::wstring& id, const std::wstring& session, bool ok,
                     const std::wstring& json) {
  RunInTools(L"sillReply(" + id + L',' + ToJsonString(session) + (ok ? L",true," : L",false,") +
             json + L')');
}

void DevTools::RunInTools(const std::wstring& script) {
  tools_->CallDevToolsProtocolMethod(
      L"Runtime.evaluate",
      (L"{\"expression\":" + ToJsonString(script) + L",\"silent\":true}").c_str(), nullptr);
}

void DevTools::SetSize(int width, int height) {
  controller_->put_Bounds({0, 0, std::max(width, 0), std::max(height, 0)});
}

void DevTools::SetVisible(bool visible) { controller_->put_IsVisible(visible); }

void DevTools::NotifyMoved() { controller_->NotifyParentWindowPositionChanged(); }

void DevTools::Focus() { controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); }

void DevTools::Inspect(POINT point) {
  inspect_ = point;
  if (ready_) InspectNow();
}

void DevTools::InspectNow() {
  if (!inspect_) return;
  const POINT point = *std::exchange(inspect_, std::nullopt);
  // The point is of what is seen, and the protocol wants it from the start of the document.
  page_->CallDevToolsProtocolMethod(
      L"Page.getLayoutMetrics", L"{}",
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this,
                                                                 alive = std::weak_ptr<int>(alive_),
                                                                 point](HRESULT status,
                                                                        LPCWSTR json) {
        if (alive.expired() || FAILED(status) || !json) return;
        std::wstring_view view = json;
        const size_t start = view.find(L"\"cssVisualViewport\"");
        if (start == std::wstring_view::npos) return;
        view.remove_prefix(start);
        InspectAt(point.x + std::max(JsonNumberValue(view, L"pageX"), 0LL),
                  point.y + std::max(JsonNumberValue(view, L"pageY"), 0LL));
      }).get());
}

void DevTools::InspectAt(long long x, long long y) {
  const std::wstring parameters = L"{\"x\":" + std::to_wstring(x) + L",\"y\":" +
                                  std::to_wstring(y) + L",\"includeUserAgentShadowDOM\":false}";
  page_->CallDevToolsProtocolMethod(
      L"DOM.getNodeForLocation", parameters.c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this, alive = std::weak_ptr<int>(
                                                                           alive_)](HRESULT status,
                                                                                    LPCWSTR json) {
        if (alive.expired() || FAILED(status) || !json) return;
        const long long node = JsonNumberValue(json, L"backendNodeId");
        if (node < 0) return;
        RunInTools(L"sillEvent(\"Overlay.inspectNodeRequested\",\"\",{backendNodeId:" +
                   std::to_wstring(node) + L"})");
      }).get());
}

}  // namespace sill
