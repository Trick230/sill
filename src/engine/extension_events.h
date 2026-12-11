// Tells the worker of an extension what its button and shortcuts did, which the engine has no way
// to ask for: the protocol reaches the worker from a page of the same extension that is not shown.
#pragma once

#include <functional>
#include <list>
#include <memory>
#include <string>

#include "engine/extension_view.h"
#include "platform/ui_thread.h"

namespace sill {

class ExtensionEvents {
 public:
  // Whether something in the extension was listening.
  using Done = std::function<void(bool heard)>;
  using MakeView = std::function<bool(ExtensionView::Events events,
                                      std::function<void(std::unique_ptr<ExtensionView>)> made)>;

  ExtensionEvents(UiThread& ui_thread, MakeView make_view);
  ~ExtensionEvents();
  ExtensionEvents(const ExtensionEvents&) = delete;
  ExtensionEvents& operator=(const ExtensionEvents&) = delete;

  // `page` is the address of the tab in front, which the extension is given.
  void Click(const std::wstring& id, const std::wstring& page, Done done);
  void Shortcut(const std::wstring& id, const std::string& name, const std::wstring& page,
                Done done);
  void Clear();  // closes what is left of the calls

 private:
  struct Call;
  void Start(const std::wstring& id, const wchar_t* event, const std::wstring& arguments,
             const std::wstring& page, Done done);
  void OnMade(Call& call, std::unique_ptr<ExtensionView> view);
  void Wake(Call& call);
  void OnAttached(Call& call, const std::wstring& json);
  // Later, as it may be inside a call of the engine.
  void Finish(const std::weak_ptr<Call>& call, bool heard);

  UiThread& ui_thread_;
  MakeView make_view_;
  std::list<std::shared_ptr<Call>> calls_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
