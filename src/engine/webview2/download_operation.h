// A download under way in WebView2: what it tells and what can be done to it.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "core/download_list.h"
#include "engine/webview2/com.h"

namespace sill {

struct DownloadProgress {
  int64_t received = 0;
  int64_t total = -1;  // negative when the server does not say
  std::wstring path;   // empty when the engine does not tell it yet
  DownloadState state = DownloadState::kRunning;
  std::optional<DownloadFailure> failure;  // only when it failed for a reason
};

// A copy shares the download.
class DownloadOperation {
 public:
  explicit DownloadOperation(ComPtr<ICoreWebView2DownloadOperation> operation)
      : operation_(std::move(operation)) {}

  std::wstring Url() const;
  // What the engine tells now. What it does not tell stays as it is in last.
  DownloadProgress Read(DownloadProgress last) const;
  void Pause() const { operation_->Pause(); }
  void Resume() const { operation_->Resume(); }
  void Cancel() const { operation_->Cancel(); }
  // Called on every change of its progress or state, inside the engine's own event.
  void OnChanged(std::function<void()> changed) const;

 private:
  ComPtr<ICoreWebView2DownloadOperation> operation_;
};

}  // namespace sill
