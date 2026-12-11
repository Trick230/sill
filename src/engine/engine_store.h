// The engine profile of a store. Defined by the engine behind it.
#pragma once

#include <memory>

namespace sill {

// WebView2 profile today, CefRequestContext later; made fresh per call, never kept.
struct EngineStore;
using StoreHandle = std::shared_ptr<EngineStore>;

}  // namespace sill
