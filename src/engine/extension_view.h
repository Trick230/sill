// A page of an extension in a view of the engine of its own, shown or not.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "platform/native_window.h"

namespace sill {

class ExtensionView {
 public:
  // All optional. Never destroy the view inside one of them: post it instead.
  struct Events {
    std::function<bool(const std::wstring& url)> on_navigating;  // false cancels
    std::function<void(const std::wstring& url)> on_new_window;  // always handled: no window
    std::function<void(const std::wstring& title)> on_title;
    std::function<void()> on_close;                             // window.close()
    std::function<void()> on_escape;                            // Esc key down
    std::function<void()> on_loaded;                            // navigation completed
    std::function<void(const std::wstring& json)> on_attached;  // Target.attachedToTarget params
  };
  // Nothing on the protocol, or nothing at all: nullopt. May be called before the call returns.
  using Answer = std::function<void(std::optional<std::wstring> json)>;

  struct Impl;
  explicit ExtensionView(std::unique_ptr<Impl> impl);
  ExtensionView(const ExtensionView&) = delete;
  ExtensionView& operator=(const ExtensionView&) = delete;
  ~ExtensionView();  // closes it

  void HideEngineUi();  // no tools, status bar or menus of the engine
  void SetVisible(bool visible);
  void SetBounds(int x, int y, int width, int height);
  void Focus();
  void Navigate(const std::wstring& url);
  void RunScript(const std::wstring& script, Answer done);
  void Call(const std::wstring& method, const std::wstring& params, Answer done = {});
  void CallInSession(const std::wstring& session, const std::wstring& method,
                     const std::wstring& params, Answer done);

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace sill
