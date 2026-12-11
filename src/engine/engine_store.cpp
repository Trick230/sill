#include "engine/engine_store.h"

#include "engine/webview2_engine_store.h"

namespace sill {

bool ClearBrowsingData(const StoreHandle& store) {
  const auto profile2 = SILL_AS(store->profile, ICoreWebView2Profile2);
  return profile2 && SUCCEEDED(profile2->ClearBrowsingDataAll(nullptr));
}

}  // namespace sill
