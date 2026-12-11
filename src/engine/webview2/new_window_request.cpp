#include "engine/new_window_request.h"

#include <utility>

#include "engine/webview2/new_window_request.h"
#include "engine/webview2/tab_view.h"

namespace sill {
namespace {

void Complete(const ComPtr<ICoreWebView2NewWindowRequestedEventArgs>& args,
              const ComPtr<ICoreWebView2Deferral>& deferral) {
  args->put_Handled(TRUE);
  deferral->Complete();
}

}  // namespace

struct PendingWindow::Impl {
  std::function<void(std::function<void()>)> post;
  ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
  ComPtr<ICoreWebView2Deferral> deferral;
  bool given = false;
};

PendingWindow::PendingWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

PendingWindow::~PendingWindow() {
  // Later: this may be let go inside the engine's own call.
  if (!impl_->given) {
    impl_->post([args = impl_->args, deferral = impl_->deferral] { Complete(args, deferral); });
  }
}

void PendingWindow::Give(TabView& view) {
  impl_->given = true;
  impl_->args->put_NewWindow(view.core());
  Complete(impl_->args, impl_->deferral);
}

NewWindowRequest::NewWindowRequest(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

NewWindowRequest::~NewWindowRequest() = default;

bool NewWindowRequest::user_initiated() const {
  BOOL user_initiated = FALSE;
  impl_->args->get_IsUserInitiated(&user_initiated);
  return user_initiated != FALSE;
}

std::wstring NewWindowRequest::url() const {
  CoString uri;
  impl_->args->get_Uri(uri.Out());
  return uri.c_str();
}

bool NewWindowRequest::has_size() const {
  ComPtr<ICoreWebView2WindowFeatures> features;
  BOOL sized = FALSE;
  if (SUCCEEDED(impl_->args->get_WindowFeatures(features.Out()))) features->get_HasSize(&sized);
  return sized != FALSE;
}

void NewWindowRequest::Refuse() { impl_->args->put_Handled(TRUE); }

std::shared_ptr<PendingWindow> NewWindowRequest::Defer(
    std::function<void(std::function<void()>)> post) {
  ComPtr<ICoreWebView2Deferral> deferral;
  if (FAILED(impl_->args->GetDeferral(deferral.Out()))) return nullptr;
  auto impl = std::make_unique<PendingWindow::Impl>();
  impl->post = std::move(post);
  impl->args = impl_->args;
  impl->deferral = std::move(deferral);
  return std::make_shared<PendingWindow>(std::move(impl));
}

}  // namespace sill
