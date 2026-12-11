#include "engine/page_notice.h"

#include <utility>

#include "engine/webview2/page_notice.h"

namespace sill {

struct PageNotice::Impl {
  ComPtr<ICoreWebView2Notification> notification;
};

PageNotice::PageNotice(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

PageNotice::~PageNotice() = default;

std::wstring PageNotice::Title() const {
  CoString title;
  impl_->notification->get_Title(title.Out());
  return title.c_str();
}

std::wstring PageNotice::Body() const {
  CoString body;
  impl_->notification->get_Body(body.Out());
  return body.c_str();
}

bool PageNotice::Stays() const {
  BOOL stays = FALSE;
  impl_->notification->get_RequiresInteraction(&stays);
  return stays != FALSE;
}

void PageNotice::Shown() { impl_->notification->ReportShown(); }

void PageNotice::Clicked() { impl_->notification->ReportClicked(); }

void PageNotice::Closed() { impl_->notification->ReportClosed(); }

void PageNotice::OnCloseRequested(std::function<void()> requested) {
  EventRegistrationToken token;
  impl_->notification->add_CloseRequested(
      SILL_CALLBACK(NotificationCloseRequestedEventHandler,
                    [requested = std::move(requested)](ICoreWebView2Notification*, IUnknown*) {
                      requested();
                    })
          .get(),
      &token);
}

std::shared_ptr<PageNotice> MakePageNotice(ICoreWebView2Notification* notification) {
  auto impl = std::make_unique<PageNotice::Impl>();
  impl->notification = ComPtr<ICoreWebView2Notification>::Share(notification);
  return std::make_shared<PageNotice>(std::move(impl));
}

}  // namespace sill
