// A download starting in WebView2, with what the downloads need to answer it.
#pragma once

#include <memory>
#include <optional>
#include <string>

#include "engine/download_start.h"
#include "engine/webview2/com.h"
#include "engine/webview2/download_operation.h"

namespace sill {

class DownloadStart {
 public:
  explicit DownloadStart(ICoreWebView2DownloadStartingEventArgs* args)
      : args_(ComPtr<ICoreWebView2DownloadStartingEventArgs>::Share(args)) {}

  std::wstring Path() const {
    CoString path;
    args_->get_ResultFilePath(path.Out());
    return path.c_str();
  }
  void SetPath(const std::wstring& path) { args_->put_ResultFilePath(path.c_str()); }
  bool Handled() const {
    BOOL handled = FALSE;
    args_->get_Handled(&handled);
    return handled != FALSE;
  }
  void SetHandled(bool handled) { args_->put_Handled(handled ? TRUE : FALSE); }
  void Cancel() { args_->put_Cancel(TRUE); }
  std::optional<DownloadOperation> Operation() const {
    ComPtr<ICoreWebView2DownloadOperation> operation;
    if (FAILED(args_->get_DownloadOperation(operation.Out())) || !operation) return std::nullopt;
    return DownloadOperation(std::move(operation));
  }

  // Holds the engine's answer back, for a copy that may outlive the event. Null when it cannot.
  std::shared_ptr<DownloadStart> Defer() {
    auto later = std::make_shared<DownloadStart>(args_.get());
    if (FAILED(args_->GetDeferral(later->deferral_.Out()))) return nullptr;
    return later;
  }
  // Lets the engine go on, after Defer.
  void Complete() {
    if (deferral_) deferral_->Complete();
  }

 private:
  ComPtr<ICoreWebView2DownloadStartingEventArgs> args_;
  ComPtr<ICoreWebView2Deferral> deferral_;
};

}  // namespace sill
