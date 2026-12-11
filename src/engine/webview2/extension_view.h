// A controller of WebView2 as a view of an extension.
#pragma once

#include <memory>

#include "engine/engine_controller.h"
#include "engine/extension_view.h"
#include "engine/webview2/com.h"

namespace sill {

// Registers the events before anything navigates. Null if it has no view: the controller is closed.
std::unique_ptr<ExtensionView> MakeExtensionViewOf(std::unique_ptr<EngineController> engine,
                                                   ExtensionView::Events events);

}  // namespace sill
