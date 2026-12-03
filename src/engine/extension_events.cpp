#include "engine/extension_events.h"

#include <string_view>
#include <utility>

#include "core/json.h"
#include "core/json_text.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr UINT kMostMs = 10'000;

// `EVENT` is heard once the script of the worker has run. The tab is the one that is in front, told
// by its address where the extension may see it, or else the one that was seen last. The address is
// only ever compared: code of the extension must not get hold of it.
constexpr wchar_t kDispatch[] =
    LR"js((async () => {
  let event;
  for (let i = 0; i < 40; ++i) {
    event = globalThis.chrome?.EVENT;
    if (event?.hasListeners()) break;
    await new Promise((go) => setTimeout(go, 50));
  }
  if (!event?.hasListeners()) return false;
  const own = chrome.runtime.getURL('');
  const page = PAGE;
  const tabs = (await chrome.tabs.query({}))
      .filter((tab) => OWN || !tab.url?.startsWith(own))
      .sort((a, b) => (b.lastAccessed || 0) - (a.lastAccessed || 0));
  const tab = tabs.find((one) => one.url === page) || tabs[0];
  event.dispatch(ARGUMENTStab);
  return true;
})())js";

void Replace(std::wstring& text, std::wstring_view what, std::wstring_view with) {
  const size_t at = text.find(what);
  if (at != std::wstring::npos) text.replace(at, what.size(), with);
}

}  // namespace

struct ExtensionEvents::Call {
  ~Call() {
    if (receiver) receiver->remove_DevToolsProtocolEventReceived(token);
    receiver.Reset();
    view.Reset();
    if (controller) controller->Close();
  }

  std::wstring base;  // of the addresses of the extension
  std::wstring script;
  Done done;
  ComPtr<ICoreWebView2Controller> controller;
  ComPtr<ICoreWebView2> view;
  ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
  EventRegistrationToken token{};
  bool told = false;
};

ExtensionEvents::ExtensionEvents(UiThread& ui_thread, MakeView make_view)
    : ui_thread_(ui_thread), make_view_(std::move(make_view)) {}

ExtensionEvents::~ExtensionEvents() { Clear(); }

void ExtensionEvents::Clear() { std::exchange(calls_, {}).clear(); }

void ExtensionEvents::Click(const std::wstring& id, const std::wstring& page, Done done) {
  Start(id, L"action?.onClicked", L"", page, std::move(done));
}

void ExtensionEvents::Shortcut(const std::wstring& id, const std::string& name,
                               const std::wstring& page, Done done) {
  Start(id, L"commands?.onCommand", ToJsonString(FromUtf8(name)) + L", ", page, std::move(done));
}

void ExtensionEvents::Start(const std::wstring& id, const wchar_t* event,
                            const std::wstring& arguments, const std::wstring& page, Done done) {
  auto call = std::make_shared<Call>();
  call->base = L"chrome-extension://" + id + L"/";
  // One at a time of each extension: each is a view of the engine.
  for (const auto& other : calls_) {
    if (other->base == call->base) return;
  }
  call->script = kDispatch;
  Replace(call->script, L"EVENT", event);
  Replace(call->script, L"ARGUMENTS", arguments);
  Replace(call->script, L"OWN", page.starts_with(call->base) ? L"true" : L"false");
  Replace(call->script, L"PAGE", ToJsonString(page));
  call->done = std::move(done);
  const std::weak_ptr<Call> weak = call;
  calls_.push_back(std::move(call));
  const std::weak_ptr<int> alive = alive_;
  const bool started = make_view_([this, alive, weak](ICoreWebView2Controller* controller) {
    const auto made = weak.lock();
    if (alive.expired() || !made || !controller) {
      if (controller) controller->Close();
      if (!alive.expired()) Finish(weak, false);
      return;
    }
    OnMade(*made, controller);
  });
  if (!started) {
    Finish(weak, false);
    return;
  }
  ui_thread_.PostDelayed(kMostMs, [this, alive, weak] {
    if (!alive.expired()) Finish(weak, false);
  });
}

void ExtensionEvents::OnMade(Call& call, ICoreWebView2Controller* controller) {
  call.controller = ComPtr<ICoreWebView2Controller>::Share(controller);
  controller->put_IsVisible(FALSE);
  std::weak_ptr<Call> weak;
  for (const auto& one : calls_) {
    if (one.get() == &call) weak = one;
  }
  const std::weak_ptr<int> alive = alive_;
  const auto ours = [alive, weak]() -> std::shared_ptr<Call> {
    return alive.expired() ? nullptr : weak.lock();
  };
  EventRegistrationToken token{};
  if (FAILED(controller->get_CoreWebView2(call.view.Out())) ||
      FAILED(call.view->GetDevToolsProtocolEventReceiver(L"Target.attachedToTarget",
                                                         call.receiver.Out()))) {
    Finish(weak, false);
    return;
  }
  call.receiver->add_DevToolsProtocolEventReceived(
      SILL_CALLBACK(
          DevToolsProtocolEventReceivedEventHandler,
          [this, ours](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) {
            CoString json;
            const auto call = ours();
            if (call && SUCCEEDED(args->get_ParameterObjectAsJson(json.Out()))) {
              OnAttached(*call, json.c_str());
            }
          })
          .get(),
      &call.token);
  call.view->add_NavigationCompleted(
      SILL_CALLBACK(NavigationCompletedEventHandler,
                    [this, ours](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) {
                      if (const auto call = ours()) Wake(*call);
                    })
          .get(),
      &token);
  // The one page that every extension has.
  call.view->Navigate((call.base + L"manifest.json").c_str());
}

void ExtensionEvents::Wake(Call& call) {
  call.view->CallDevToolsProtocolMethod(
      L"Target.setAutoAttach",
      L"{\"autoAttach\":true,\"waitForDebuggerOnStart\":false,\"flatten\":true}", nullptr);
  call.view->CallDevToolsProtocolMethod(L"ServiceWorker.enable", L"{}", nullptr);
  call.view->CallDevToolsProtocolMethod(
      L"ServiceWorker.startWorker", (L"{\"scopeURL\":" + ToJsonString(call.base) + L"}").c_str(),
      nullptr);
}

void ExtensionEvents::OnAttached(Call& call, const std::wstring& json) {
  const auto event = Json::Parse(ToUtf8(json));
  if (!event || call.told) return;
  const Json& target = (*event)["targetInfo"];
  if (target["type"].string != "service_worker" ||
      !FromUtf8(target["url"].string).starts_with(call.base)) {
    return;
  }
  std::weak_ptr<Call> weak;
  for (const auto& one : calls_) {
    if (one.get() == &call) weak = one;
  }
  const auto view11 = SILL_AS(call.view, ICoreWebView2_11);
  if (!view11) {
    Finish(weak, false);
    return;
  }
  call.told = true;
  view11->CallDevToolsProtocolMethodForSession(
      FromUtf8((*event)["sessionId"].string).c_str(), L"Runtime.evaluate",
      (L"{\"awaitPromise\":true,\"returnByValue\":true,\"userGesture\":true,\"expression\":" +
       ToJsonString(call.script) + L"}")
          .c_str(),
      SILL_CALLBACK(CallDevToolsProtocolMethodCompletedHandler, [this,
                                                                 alive = std::weak_ptr<int>(alive_),
                                                                 weak](HRESULT status,
                                                                       LPCWSTR answer) {
        if (alive.expired()) return;
        const auto heard = SUCCEEDED(status) && answer ? Json::Parse(ToUtf8(answer)) : std::nullopt;
        Finish(weak, heard && (*heard)["result"]["value"].boolean);
      }).get());
}

void ExtensionEvents::Finish(const std::weak_ptr<Call>& call, bool heard) {
  ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), call, heard] {
    if (alive.expired()) return;
    const auto ended = call.lock();
    if (!ended) return;
    calls_.remove(ended);
    if (ended->done) ended->done(heard);
  });
}

}  // namespace sill
