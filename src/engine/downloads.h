// The downloads of every page, and their list on disk.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "core/download_list.h"
#include "engine/com.h"
#include "platform/ui_thread.h"

namespace sill {

class Downloads {
 public:
  Downloads(UiThread& ui_thread, std::wstring list_path);
  Downloads(const Downloads&) = delete;
  Downloads& operator=(const Downloads&) = delete;

  void Attach(HWND parent) { parent_ = parent; }
  // An empty folder is the one of Windows.
  void Configure(std::wstring folder, bool ask_where);
  void SetChanged(std::function<void()> changed) { changed_ = std::move(changed); }

  // Called inside the engine's own event.
  void SetStarted(std::function<void()> started) { started_ = std::move(started); }

  // A page starts one. May ask the user where to.
  // Of a private one nothing is written down.
  void OnStarting(ICoreWebView2DownloadStartingEventArgs* args, bool is_private);

  const DownloadList& list() const { return list_; }

  void OnEngineGone();  // what was under way is lost

  void Pause(uint32_t id);
  void Resume(uint32_t id);
  void Cancel(uint32_t id);
  void Remove(uint32_t id);  // from the list only
  void RemoveFinished();
  void RemovePrivate();

 private:
  void Choose(ComPtr<ICoreWebView2DownloadStartingEventArgs> args,
              ComPtr<ICoreWebView2Deferral> deferral, bool is_private);
  void Follow(ICoreWebView2DownloadStartingEventArgs* args, const std::wstring& path,
              bool is_private);
  void Update(uint32_t id);
  void Changed(bool save);
  ICoreWebView2DownloadOperation* OperationOf(uint32_t id) const;

  UiThread& ui_thread_;
  std::wstring list_path_;
  std::wstring folder_;
  bool ask_where_ = false;
  uint64_t told_at_ = 0;
  HWND parent_ = nullptr;
  std::function<void()> changed_;
  std::function<void()> started_;
  DownloadList list_;
  std::map<uint32_t, ComPtr<ICoreWebView2DownloadOperation>> operations_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
