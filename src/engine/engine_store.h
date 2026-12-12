// The engine profile of a store. Defined by the engine behind it.
#pragma once

#include <memory>

namespace sill {

// WebView2 profile today, CefRequestContext later; made fresh per call, and kept no longer than
// until the answer to it.
struct EngineStore;
using StoreHandle = std::shared_ptr<EngineStore>;

// Everything the store holds of its pages' browsing. False when the engine did not do it.
bool ClearBrowsingData(const StoreHandle& store);

}  // namespace sill
