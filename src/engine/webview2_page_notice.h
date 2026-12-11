// A notification of WebView2 as a page notice.
#pragma once

#include <memory>

#include "engine/com.h"
#include "engine/page_notice.h"

namespace sill {

std::shared_ptr<PageNotice> MakePageNotice(ICoreWebView2Notification* notification);

}  // namespace sill
