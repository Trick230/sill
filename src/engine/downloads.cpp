#include "engine/downloads.h"

#include <algorithm>
#include <cwchar>
#include <utility>

#include "core/free_path.h"
#include "core/path.h"
#include "core/url_input.h"
#include "engine/webview2/download_start.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

constexpr size_t kMaxUrl = 2'048;
constexpr UINT kAskMs = 1'500;     // that a file is checked before the user is asked about it
constexpr uint64_t kTellMs = 250;  // how often progress is told

}  // namespace

struct Downloads::Backend {
  std::map<uint32_t, DownloadOperation> operations;

  const DownloadOperation* Of(uint32_t id) const {
    const auto it = operations.find(id);
    return it == operations.end() ? nullptr : &it->second;
  }
};

Downloads::Downloads(UiThread& ui_thread, std::wstring list_path)
    : ui_thread_(ui_thread),
      list_path_(std::move(list_path)),
      backend_(std::make_unique<Backend>()) {
  list_.Decode(ReadWholeFile(list_path_).value_or(""));
}

Downloads::~Downloads() = default;

void Downloads::Configure(std::wstring folder, bool ask_where) {
  folder_ = std::move(folder);
  ask_where_ = ask_where;
}

void Downloads::OnStarting(TabId tab, DownloadStart& start, bool is_private) {
  // The engine shows no list of its own, unless it may have something to ask there: without it the
  // file would wait for ever.
  if (!MayBeAskedAbout(start.Path())) start.SetHandled(true);
  if (ask_where_) {
    const std::shared_ptr<DownloadStart> later = start.Defer();
    if (!later) return;
    // The dialog has a message loop of its own, which must not run inside the engine's call.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), tab, later, is_private] {
      if (!alive.expired()) Choose(tab, later, is_private);
    });
    return;
  }
  std::wstring path = start.Path();
  if (!folder_.empty() && FileExists(folder_)) {
    path = FreePath(JoinPath(folder_, FileName(path)), [this](const std::wstring& other) {
      return FileExists(other) ||
             std::ranges::any_of(list_.items(), [&other](const Download& item) {
               return item.IsActive() && lstrcmpiW(item.path.c_str(), other.c_str()) == 0;
             });
    });
    start.SetPath(path);
  }
  Follow(tab, start, path, is_private);
}

void Downloads::Choose(TabId tab, std::shared_ptr<DownloadStart> start, bool is_private) {
  std::wstring first = start->Path();
  if (!folder_.empty() && FileExists(folder_)) first = JoinPath(folder_, FileName(first));
  const std::weak_ptr<int> alive = alive_;
  PickSaveName(parent_, first,
               [this, alive, tab, start, is_private](std::optional<std::wstring> path) {
                 if (path) {
                   start->SetPath(*path);
                   if (MayBeAskedAbout(*path)) start->SetHandled(false);  // under another name
                   if (!alive.expired()) Follow(tab, *start, *path, is_private);
                 } else {
                   start->Cancel();
                 }
                 start->Complete();
               });
}

void Downloads::RemovePrivate() {
  std::vector<uint32_t> ids;
  for (const Download& item : list_.items()) {
    if (item.transient) ids.push_back(item.id);
  }
  for (const uint32_t id : ids) {
    Cancel(id);
    backend_->operations.erase(id);
  }
  list_.RemoveTransient();
  if (!ids.empty()) Changed(true);
}

void Downloads::Follow(TabId tab, DownloadStart& start, const std::wstring& path, bool is_private) {
  const std::optional<DownloadOperation> operation = start.Operation();
  if (!operation) return;
  const std::wstring url = operation->Url();
  Download download;
  download.time = UnixNow();
  // Not those that hold the data themselves.
  if (IsWebUrl(url) && url.size() <= kMaxUrl) download.url = url;
  download.path = path;
  download.transient = is_private;
  const uint32_t id = list_.Add(std::move(download));
  backend_->operations.insert_or_assign(id, *operation);
  if (!start.Handled()) {
    tabs_[id] = tab;
  }
  const std::weak_ptr<int> alive = alive_;
  operation->OnChanged([this, alive, id] {
    if (!alive.expired()) Update(id);
  });
  Update(id);
  Changed(true);
  if (started_) started_();
}

void Downloads::Update(uint32_t id) {
  Download* download = list_.Find(id);
  const DownloadOperation* operation = backend_->Of(id);
  if (!download || !operation) return;
  DownloadProgress seen;
  seen.received = download->received;
  seen.total = download->total;
  const DownloadProgress now = operation->Read(seen);
  download->received = now.received;
  download->total = now.total;
  if (!now.path.empty()) download->path = now.path;
  const DownloadState before = download->state;
  download->state = now.state;
  if (now.failure) download->failure = *now.failure;
  bool tell = download->state != before;
  if (download->IsBeingChecked() && tabs_.contains(id) && asked_.insert(id).second) {
    tell = true;  // there is something to press
    ui_thread_.PostDelayed(kAskMs, [this, alive = std::weak_ptr<int>(alive_), id] {
      if (!alive.expired()) Ask(id);
    });
  }
  if (!download->IsActive()) {
    if (const auto it = tabs_.find(id); it != tabs_.end()) {
      const TabId tab = it->second;
      tabs_.erase(it);
      // Unless it asks about another one.
      const bool last = std::ranges::none_of(asked_, [this, tab](uint32_t other) {
        const auto found = tabs_.find(other);
        return found != tabs_.end() && found->second == tab;
      });
      if (asked_.erase(id) > 0 && last) {
        ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), tab] {
          if (!alive.expired() && engine_list_) engine_list_(tab, EngineList::kHide);
        });
      }
    }
    // Not inside the operation's own event.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
      if (!alive.expired()) backend_->operations.erase(id);
    });
  }
  Changed(tell);
}

void Downloads::Changed(bool save) {
  if (save) WriteFileAtomic(list_path_, list_.Encode());
  const uint64_t now = GetTickCount64();
  if (!save && now - told_at_ < kTellMs) return;
  told_at_ = now;
  if (changed_) changed_();
}

void Downloads::OnEngineGone() {
  backend_->operations.clear();
  tabs_.clear();
  asked_.clear();
  std::vector<uint32_t> lost;
  for (const Download& item : list_.items()) {
    if (item.IsActive()) lost.push_back(item.id);
  }
  for (const uint32_t id : lost) list_.Find(id)->state = DownloadState::kFailed;
  if (!lost.empty()) Changed(true);
}

void Downloads::Ask(uint32_t id) {
  const Download* waiting = list_.Find(id);
  const auto it = tabs_.find(id);
  if (!waiting || it == tabs_.end() || !waiting->IsBeingChecked()) {
    asked_.erase(id);  // it was paused, and may come back to it
    return;
  }
  // The user may be at something else: the card says that it waits.
  if (!engine_list_ || engine_list_(it->second, EngineList::kIfInFront)) return;
  if (started_) started_();
}

void Downloads::Answer(uint32_t id) {
  const auto it = tabs_.find(id);
  if (it != tabs_.end() && engine_list_) engine_list_(it->second, EngineList::kShow);
}

void Downloads::Pause(uint32_t id) {
  if (auto* operation = backend_->Of(id)) operation->Pause();
  Update(id);
}

void Downloads::Resume(uint32_t id) {
  if (auto* operation = backend_->Of(id)) operation->Resume();
  Update(id);
}

void Downloads::Cancel(uint32_t id) {
  if (auto* operation = backend_->Of(id)) operation->Cancel();
  Update(id);
}

void Downloads::Remove(uint32_t id) {
  list_.Remove(id);
  Changed(true);
}

void Downloads::RemoveFinished() {
  list_.RemoveFinished();
  Changed(true);
}

}  // namespace sill
