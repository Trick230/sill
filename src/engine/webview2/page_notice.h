// A notification of WebView2 as a page notice.
#pragma once

#include <memory>

#include "engine/page_notice.h"
#include "engine/webview2/com.h"

namespace sill {

std::shared_ptr<PageNotice> MakePageNotice(ICoreWebView2Notification* notification);

}  // namespace sill
