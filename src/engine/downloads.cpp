#include "engine/downloads.h"

#include <algorithm>
#include <cwchar>
#include <utility>

#include "core/url_input.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

constexpr size_t kMaxUrl = 2'048;
constexpr uint64_t kTellMs = 250;  // how often progress is told

}  // namespace

Downloads::Downloads(UiThread& ui_thread, std::wstring list_path)
    : ui_thread_(ui_thread), list_path_(std::move(list_path)) {
  list_.Decode(ReadWholeFile(list_path_).value_or(""));
}

void Downloads::Configure(std::wstring folder, bool ask_where) {
  folder_ = std::move(folder);
  ask_where_ = ask_where;
}

void Downloads::OnStarting(ICoreWebView2DownloadStartingEventArgs* args, bool is_private) {
  args->put_Handled(TRUE);  // the engine shows no list of its own
  if (ask_where_) {
    ComPtr<ICoreWebView2Deferral> deferral;
    if (FAILED(args->GetDeferral(deferral.Out()))) return;
    // The dialog has a message loop of its own, which must not run inside the engine's call.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), deferral, is_private,
                     shared = ComPtr<ICoreWebView2DownloadStartingEventArgs>::Share(args)] {
      if (!alive.expired()) Choose(shared, deferral, is_private);
    });
    return;
  }
  CoString suggested;
  args->get_ResultFilePath(suggested.Out());
  std::wstring path = suggested.c_str();
  if (!folder_.empty() && FileExists(folder_)) {
    path = FreePath(folder_ + L'\\' + FileName(path), [this](const std::wstring& other) {
      return std::ranges::any_of(list_.items(), [&other](const Download& item) {
        return item.IsActive() && lstrcmpiW(item.path.c_str(), other.c_str()) == 0;
      });
    });
    args->put_ResultFilePath(path.c_str());
  }
  Follow(args, path, is_private);
}

void Downloads::Choose(ComPtr<ICoreWebView2DownloadStartingEventArgs> args,
                       ComPtr<ICoreWebView2Deferral> deferral, bool is_private) {
  CoString suggested;
  args->get_ResultFilePath(suggested.Out());
  std::wstring start = suggested.c_str();
  if (!folder_.empty() && FileExists(folder_)) start = folder_ + L'\\' + FileName(start);
  const std::weak_ptr<int> alive = alive_;
  const auto path = PickSaveName(parent_, start);
  if (path) {
    args->put_ResultFilePath(path->c_str());
    if (!alive.expired()) Follow(args.get(), *path, is_private);
  } else {
    args->put_Cancel(TRUE);
  }
  deferral->Complete();
}

void Downloads::RemovePrivate() {
  std::vector<uint32_t> ids;
  for (const Download& item : list_.items()) {
    if (item.transient) ids.push_back(item.id);
  }
  for (const uint32_t id : ids) {
    Cancel(id);
    operations_.erase(id);
  }
  list_.RemoveTransient();
  if (!ids.empty()) Changed(true);
}

void Downloads::Follow(ICoreWebView2DownloadStartingEventArgs* args, const std::wstring& path,
                       bool is_private) {
  ComPtr<ICoreWebView2DownloadOperation> operation;
  if (FAILED(args->get_DownloadOperation(operation.Out()))) return;
  CoString url;
  operation->get_Uri(url.Out());
  Download download;
  download.time = UnixNow();
  // Not those that hold the data themselves.
  if (IsWebUrl(url.c_str()) && wcslen(url.c_str()) <= kMaxUrl) download.url = url.c_str();
  download.path = path;
  download.transient = is_private;
  const uint32_t id = list_.Add(std::move(download));
  operations_[id] = operation;
  const std::weak_ptr<int> alive = alive_;
  EventRegistrationToken token;
  operation->add_BytesReceivedChanged(
      SILL_CALLBACK(BytesReceivedChangedEventHandler,
                    [this, alive, id](ICoreWebView2DownloadOperation*, IUnknown*) {
                      if (!alive.expired()) Update(id);
                    })
          .get(),
      &token);
  operation->add_StateChanged(
      SILL_CALLBACK(StateChangedEventHandler,
                    [this, alive, id](ICoreWebView2DownloadOperation*, IUnknown*) {
                      if (!alive.expired()) Update(id);
                    })
          .get(),
      &token);
  Update(id);
  Changed(true);
  if (started_) started_();
}

void Downloads::Update(uint32_t id) {
  Download* download = list_.Find(id);
  ICoreWebView2DownloadOperation* operation = OperationOf(id);
  if (!download || !operation) return;
  operation->get_BytesReceived(&download->received);
  operation->get_TotalBytesToReceive(&download->total);
  CoString path;
  if (SUCCEEDED(operation->get_ResultFilePath(path.Out())) && path.c_str()[0] != L'\0') {
    download->path = path.c_str();
  }
  COREWEBVIEW2_DOWNLOAD_STATE state{};
  const bool gone = FAILED(operation->get_State(&state));
  COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason{};
  operation->get_InterruptReason(&reason);
  const DownloadState before = download->state;
  if (gone) {
    download->state = DownloadState::kFailed;
  } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) {
    download->state = DownloadState::kRunning;
  } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
    download->state = DownloadState::kDone;
  } else if (reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_PAUSED) {
    download->state = DownloadState::kPaused;
  } else if (reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED) {
    download->state = DownloadState::kCancelled;
  } else {
    download->state = DownloadState::kFailed;
  }
  if (!download->IsActive()) {
    // Not inside the operation's own event.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), id] {
      if (!alive.expired()) operations_.erase(id);
    });
  }
  Changed(download->state != before);
}

void Downloads::Changed(bool save) {
  if (save) WriteFileAtomic(list_path_, list_.Encode());
  const uint64_t now = GetTickCount64();
  if (!save && now - told_at_ < kTellMs) return;
  told_at_ = now;
  if (changed_) changed_();
}

ICoreWebView2DownloadOperation* Downloads::OperationOf(uint32_t id) const {
  const auto it = operations_.find(id);
  return it == operations_.end() ? nullptr : it->second.get();
}

void Downloads::OnEngineGone() {
  operations_.clear();
  std::vector<uint32_t> lost;
  for (const Download& item : list_.items()) {
    if (item.IsActive()) lost.push_back(item.id);
  }
  for (const uint32_t id : lost) list_.Find(id)->state = DownloadState::kFailed;
  if (!lost.empty()) Changed(true);
}

void Downloads::Pause(uint32_t id) {
  if (auto* operation = OperationOf(id)) operation->Pause();
  Update(id);
}

void Downloads::Resume(uint32_t id) {
  if (auto* operation = OperationOf(id)) operation->Resume();
  Update(id);
}

void Downloads::Cancel(uint32_t id) {
  if (auto* operation = OperationOf(id)) operation->Cancel();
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
