// What a new window of WebView2 holds, for the engine's own code.
#pragma once

#include "engine/new_window_request.h"
#include "engine/webview2/com.h"

namespace sill {

struct NewWindowRequest::Impl {
  ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
};

}  // namespace sill
