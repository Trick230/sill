// The WebView2 controller of a view. Closes it, unless someone took it over.
#pragma once

#include <utility>

#include "engine/engine_controller.h"
#include "engine/webview2/com.h"

namespace sill {

class EngineController {
 public:
  explicit EngineController(ComPtr<ICoreWebView2Controller> controller)
      : controller_(std::move(controller)) {}
  EngineController(const EngineController&) = delete;
  EngineController& operator=(const EngineController&) = delete;
  ~EngineController() {
    if (controller_) controller_->Close();
  }

  // For the one that closes it from now on: this one does nothing more.
  ComPtr<ICoreWebView2Controller> Take() { return std::move(controller_); }
  ICoreWebView2Controller* get() const { return controller_.get(); }

 private:
  ComPtr<ICoreWebView2Controller> controller_;
};

}  // namespace sill
