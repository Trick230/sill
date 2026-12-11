// The developer tools of one page, in a view of their own beside it. The engine carries their
// interface; what they ask of the page goes through the protocol of the two views, and no port is
// opened.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/engine_controller.h"
#include "engine/webview2/com.h"

namespace sill {

class TabView;

class DevTools {
 public:
  struct Callbacks {
    std::function<bool(UINT key, bool repeated)> on_key;   // true when the tools must not see it
    std::function<void(const std::wstring& url)> on_open;  // a link was followed
  };

  // `controller` is of the view that the tools are shown in, `page` the one they inspect.
  DevTools(std::unique_ptr<EngineController> controller, TabView& page, Callbacks callbacks);
  ~DevTools();
  DevTools(const DevTools&) = delete;
  DevTools& operator=(const DevTools&) = delete;

  void SetSize(int width, int height);
  void SetVisible(bool visible);
  void Focus();
  bool ready() const { return ready_; }  // they have the document of the page
  void NotifyMoved();
  // Shows the element at a point of the page, in its own pixels.
  void Inspect(POINT point);

 private:
  using Receiver = ComPtr<ICoreWebView2DevToolsProtocolEventReceiver>;

  void Listen();
  void Start();
  void OnMessage(const std::wstring& message);
  void Reply(const std::wstring& id, const std::wstring& session, bool ok,
             const std::wstring& json);
  void RunInTools(const std::wstring& script);
  void InspectNow();
  void InspectAt(long long x, long long y);  // of the document

  ComPtr<ICoreWebView2Controller> controller_;
  ComPtr<ICoreWebView2> tools_;
  ComPtr<ICoreWebView2> page_;
  Callbacks callbacks_;
  std::vector<std::pair<Receiver, EventRegistrationToken>> events_;
  std::vector<std::wstring> scripts_;  // that the tools put in the page
  std::optional<POINT> inspect_;       // once the tools know the document
  bool ready_ = false;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
