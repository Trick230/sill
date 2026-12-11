// The downloads of every page, and their list on disk.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "core/download_list.h"
#include "core/tab_model.h"
#include "engine/download_start.h"
#include "platform/native_window.h"
#include "platform/ui_thread.h"

namespace sill {

class Downloads {
 public:
  Downloads(UiThread& ui_thread, std::wstring list_path);
  ~Downloads();
  Downloads(const Downloads&) = delete;
  Downloads& operator=(const Downloads&) = delete;

  void Attach(NativeWindow parent) { parent_ = parent; }
  // An empty folder is the one of Windows.
  void Configure(std::wstring folder, bool ask_where);
  void SetChanged(std::function<void()> changed) { changed_ = std::move(changed); }

  // Called inside the engine's own event.
  void SetStarted(std::function<void()> started) { started_ = std::move(started); }

  // A page starts one. May ask the user where to.
  // Of a private one nothing is written down.
  void OnStarting(TabId tab, DownloadStart& start, bool is_private);
  // The list of the engine, over the page of a tab: only there can the user answer what it asks
  // about a file. False when it is not shown.
  enum class EngineList { kHide, kIfInFront, kShow };
  void SetEngineList(std::function<bool(TabId tab, EngineList how)> engine_list) {
    engine_list_ = std::move(engine_list);
  }
  bool CanAnswer(uint32_t id) const { return tabs_.contains(id); }
  void Answer(uint32_t id);

  const DownloadList& list() const { return list_; }

  void OnEngineGone();  // what was under way is lost

  void Pause(uint32_t id);
  void Resume(uint32_t id);
  void Cancel(uint32_t id);
  void Remove(uint32_t id);  // from the list only
  void RemoveFinished();
  void RemovePrivate();

 private:
  void Choose(TabId tab, std::shared_ptr<DownloadStart> start, bool is_private);
  void Follow(TabId tab, DownloadStart& start, const std::wstring& path, bool is_private);
  void Update(uint32_t id);
  void Ask(uint32_t id);  // when it still waits
  void Changed(bool save);
  struct Backend;  // what the engine holds for each download

  UiThread& ui_thread_;
  std::wstring list_path_;
  std::wstring folder_;
  bool ask_where_ = false;
  uint64_t told_at_ = 0;
  NativeWindow parent_ = nullptr;
  std::function<void()> changed_;
  std::function<void()> started_;
  std::function<bool(TabId, EngineList)> engine_list_;
  std::map<uint32_t, TabId> tabs_;  // of those the engine may ask about
  std::set<uint32_t> asked_;        // those that it does, or will when they are still checked
  DownloadList list_;
  std::unique_ptr<Backend> backend_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
