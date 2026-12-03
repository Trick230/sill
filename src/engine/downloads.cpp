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
constexpr UINT kAskMs = 1'500;     // that a file is checked before the user is asked about it
constexpr uint64_t kTellMs = 250;  // how often progress is told

DownloadFailure FailureOf(COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason) {
  switch (reason) {
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_MALICIOUS:
      return DownloadFailure::kHarmful;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED_BY_POLICY:
      return DownloadFailure::kPolicy;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_SECURITY_CHECK_FAILED:
      return DownloadFailure::kUnchecked;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_NO_SPACE:
      return DownloadFailure::kSpace;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED:
      return DownloadFailure::kAccess;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_NAME_TOO_LONG:
      return DownloadFailure::kName;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_TOO_LARGE:
      return DownloadFailure::kTooLarge;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_FAILED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_TRANSIENT_ERROR:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_TOO_SHORT:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_FILE_HASH_MISMATCH:
      return DownloadFailure::kFile;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_DISCONNECTED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_NETWORK_SERVER_DOWN:
      return DownloadFailure::kNetwork;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_FAILED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_NO_RANGE:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_BAD_CONTENT:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_UNEXPECTED_RESPONSE:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_CONTENT_LENGTH_MISMATCH:
      return DownloadFailure::kServer;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_UNAUTHORIZED:
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_FORBIDDEN:
      return DownloadFailure::kRights;
    case COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_SERVER_CERTIFICATE_PROBLEM:
      return DownloadFailure::kCertificate;
    default:
      return DownloadFailure::kUnknown;
  }
}

}  // namespace

Downloads::Downloads(UiThread& ui_thread, std::wstring list_path)
    : ui_thread_(ui_thread), list_path_(std::move(list_path)) {
  list_.Decode(ReadWholeFile(list_path_).value_or(""));
}

void Downloads::Configure(std::wstring folder, bool ask_where) {
  folder_ = std::move(folder);
  ask_where_ = ask_where;
}

void Downloads::OnStarting(TabId tab, ICoreWebView2DownloadStartingEventArgs* args,
                           bool is_private) {
  CoString named;
  args->get_ResultFilePath(named.Out());
  // The engine shows no list of its own, unless it may have something to ask there: without it the
  // file would wait for ever.
  if (!MayBeAskedAbout(named.c_str())) args->put_Handled(TRUE);
  if (ask_where_) {
    ComPtr<ICoreWebView2Deferral> deferral;
    if (FAILED(args->GetDeferral(deferral.Out()))) return;
    // The dialog has a message loop of its own, which must not run inside the engine's call.
    ui_thread_.Post([this, alive = std::weak_ptr<int>(alive_), tab, deferral, is_private,
                     shared = ComPtr<ICoreWebView2DownloadStartingEventArgs>::Share(args)] {
      if (!alive.expired()) Choose(tab, shared, deferral, is_private);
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
  Follow(tab, args, path, is_private);
}

void Downloads::Choose(TabId tab, ComPtr<ICoreWebView2DownloadStartingEventArgs> args,
                       ComPtr<ICoreWebView2Deferral> deferral, bool is_private) {
  CoString suggested;
  args->get_ResultFilePath(suggested.Out());
  std::wstring start = suggested.c_str();
  if (!folder_.empty() && FileExists(folder_)) start = folder_ + L'\\' + FileName(start);
  const std::weak_ptr<int> alive = alive_;
  const auto path = PickSaveName(parent_, start);
  if (path) {
    args->put_ResultFilePath(path->c_str());
    if (MayBeAskedAbout(*path)) args->put_Handled(FALSE);  // under another name
    if (!alive.expired()) Follow(tab, args.get(), *path, is_private);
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

void Downloads::Follow(TabId tab, ICoreWebView2DownloadStartingEventArgs* args,
                       const std::wstring& path, bool is_private) {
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
  BOOL handled = FALSE;
  args->get_Handled(&handled);
  if (!handled) {
    tabs_[id] = tab;
  }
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
    download->failure = FailureOf(reason);
  }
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
      if (!alive.expired()) operations_.erase(id);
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

ICoreWebView2DownloadOperation* Downloads::OperationOf(uint32_t id) const {
  const auto it = operations_.find(id);
  return it == operations_.end() ? nullptr : it->second.get();
}

void Downloads::OnEngineGone() {
  operations_.clear();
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
