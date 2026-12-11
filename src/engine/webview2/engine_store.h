// The WebView2 profile of a store.
#pragma once

#include <memory>

#include "engine/engine_store.h"
#include "engine/webview2/com.h"

namespace sill {

struct EngineStore {
  ComPtr<ICoreWebView2Profile> profile;
};

// The store a view belongs to. Null when the engine cannot tell.
inline StoreHandle StoreOfView(ICoreWebView2* view) {
  if (!view) return nullptr;
  const auto view13 = SILL_AS(ComPtr<ICoreWebView2>::Share(view), ICoreWebView2_13);
  auto store = std::make_shared<EngineStore>();
  if (!view13 || FAILED(view13->get_Profile(store->profile.Out())) || !store->profile) {
    return nullptr;
  }
  return store;
}

}  // namespace sill
