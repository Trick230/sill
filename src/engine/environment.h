// The single WebView2 browser process group. Started by the first page, not by the window.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/com.h"

namespace sill {

// The store of the pages that are private: nothing of it is kept.
inline constexpr wchar_t kPrivateStore[] = L"private";

// With dates and numbers as Windows has them, whatever the language of the engine. A store holds
// the cookies and the rest of its pages apart from those of the others; empty for the first.
HRESULT CreateController(ICoreWebView2Environment* environment, HWND parent,
                         const std::wstring& store,
                         ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* handler);

class Environment {
 public:
  // Null when the WebView2 runtime is missing or failed to start.
  using ReadyCallback = std::function<void(ICoreWebView2Environment*)>;

  Environment(std::wstring user_data_dir, bool extensions)
      : user_data_dir_(std::move(user_data_dir)), extensions_(extensions) {}
  Environment(const Environment&) = delete;
  Environment& operator=(const Environment&) = delete;

  void Get(ReadyCallback callback);

  // Forgets a browser process that died, so the next Get starts a new one.
  void Reset();

  std::vector<DWORD> ProcessIds() const;

  // Memory committed by every engine process, in MB. Zero when none runs.
  uint64_t CommitMb() const;

 private:
  void Finish(ICoreWebView2Environment* environment);

  std::wstring user_data_dir_;
  bool extensions_;
  ComPtr<ICoreWebView2Environment> environment_;
  std::vector<ReadyCallback> waiting_;
};

}  // namespace sill
