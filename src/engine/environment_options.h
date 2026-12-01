// Options for the WebView2 environment. The SDK's own implementation needs WRL, which this
// toolchain does not have.
#pragma once

#include "engine/com.h"

namespace sill {

ComPtr<ICoreWebView2EnvironmentOptions> MakeEnvironmentOptions();

}  // namespace sill
