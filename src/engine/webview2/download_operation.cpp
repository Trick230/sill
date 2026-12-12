#include "engine/webview2/download_operation.h"

#include <utility>

namespace sill {
namespace {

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

std::wstring DownloadOperation::Url() const {
  CoString url;
  operation_->get_Uri(url.Out());
  return url.c_str();
}

DownloadProgress DownloadOperation::Read(DownloadProgress last) const {
  operation_->get_BytesReceived(&last.received);
  operation_->get_TotalBytesToReceive(&last.total);
  CoString path;
  last.path.clear();
  if (SUCCEEDED(operation_->get_ResultFilePath(path.Out())) && path.c_str()[0] != L'\0') {
    last.path = path.c_str();
  }
  COREWEBVIEW2_DOWNLOAD_STATE state{};
  const bool gone = FAILED(operation_->get_State(&state));
  COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason{};
  operation_->get_InterruptReason(&reason);
  last.failure.reset();
  if (gone) {
    last.state = DownloadState::kFailed;
  } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) {
    last.state = DownloadState::kRunning;
  } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
    last.state = DownloadState::kDone;
  } else if (reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_PAUSED) {
    last.state = DownloadState::kPaused;
  } else if (reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED) {
    last.state = DownloadState::kCancelled;
  } else {
    last.state = DownloadState::kFailed;
    last.failure = FailureOf(reason);
  }
  return last;
}

void DownloadOperation::OnChanged(std::function<void()> changed) const {
  EventRegistrationToken token;
  operation_->add_BytesReceivedChanged(
      SILL_CALLBACK(BytesReceivedChangedEventHandler,
                    [changed](ICoreWebView2DownloadOperation*, IUnknown*) { changed(); })
          .get(),
      &token);
  operation_->add_StateChanged(
      SILL_CALLBACK(
          StateChangedEventHandler,
          [changed = std::move(changed)](ICoreWebView2DownloadOperation*, IUnknown*) { changed(); })
          .get(),
      &token);
}

}  // namespace sill
