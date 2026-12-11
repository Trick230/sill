// The single WebView2 browser process group. Started by the first page, not by the window.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "engine/com.h"
#include "engine/engine_controller.h"
#include "platform/native_window.h"

namespace sill {

// The store of the pages that are private: nothing of it is kept.
inline constexpr wchar_t kPrivateStore[] = L"private";

// With dates and numbers as Windows has them, whatever the language of the engine. A store holds
// the cookies and the rest of its pages apart from those of the others; empty for the first.
HRESULT CreateController(ICoreWebView2Environment* environment, HWND parent,
                         const std::wstring& store,
                         ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* handler);

// Whether the engine, or a page in it, is being started. A process that ends then leaves one of the
// engine behind that never starts nor ends.
bool IsEngineStarting();

class Environment {
 public:
  // Null when the WebView2 runtime is missing or failed to start.
  using ReadyCallback = std::function<void(ICoreWebView2Environment*)>;

  explicit Environment(std::wstring user_data_dir) : user_data_dir_(std::move(user_data_dir)) {}
  Environment(const Environment&) = delete;
  Environment& operator=(const Environment&) = delete;

  void Get(ReadyCallback callback);

  // A view of a store, in a window. `made` gets null when the engine is missing or the view could
  // not be made. Neither is called if `wanted` is set and says no by the time the engine is ready.
  void MakeView(NativeWindow parent, const std::wstring& store,
                std::function<void(std::unique_ptr<EngineController>)> made,
                std::function<bool()> wanted = {});
  // The same for the developer tools: in the store of the engine, and not counted as starting.
  void MakeToolsView(NativeWindow parent,
                     std::function<void(std::unique_ptr<EngineController>)> made,
                     std::function<bool()> wanted = {});
  // Deletes a store with all it holds. `deleted` is called only when the engine did it. Only a
  // view of a store can name it to the engine, so one is made and let go.
  void DeleteStore(NativeWindow parent, const std::wstring& store, std::function<void()> deleted,
                   std::function<bool()> wanted = {});

  // Forgets a browser process that died, so the next Get starts a new one.
  void Reset();

  std::vector<uint32_t> ProcessIds() const;

  // Memory committed by every engine process, in MB. Zero when none runs.
  uint64_t CommitMb() const;

 private:
  void Finish(ICoreWebView2Environment* environment);

  std::wstring user_data_dir_;
  ComPtr<ICoreWebView2Environment> environment_;
  std::vector<ReadyCallback> waiting_;
};

}  // namespace sill
