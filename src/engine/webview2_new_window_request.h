// What a new window of WebView2 holds, for the engine's own code.
#pragma once

#include "engine/com.h"
#include "engine/new_window_request.h"

namespace sill {

struct NewWindowRequest::Impl {
  ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args;
};

}  // namespace sill
