#include "engine/store_extensions.h"

#include <utility>

#include "core/utf.h"
#include "engine/webview2/engine_store.h"

namespace sill {
namespace {

using Found = std::function<void(ICoreWebView2BrowserExtension* extension)>;

ComPtr<ICoreWebView2Profile7> ProfileOf(const StoreHandle& store) {
  if (!store) return {};
  return SILL_AS(store->profile, ICoreWebView2Profile7);
}

void Report(const std::function<void(ExtensionChange)>& done, ExtensionChange change) {
  if (done) done(change);
}

// found gets null when there is no profile, no list or no such extension.
void FindExtension(const StoreHandle& store, const std::string& id, Found found) {
  const auto profile = ProfileOf(store);
  if (!profile) {
    found(nullptr);
    return;
  }
  const HRESULT result = profile->GetBrowserExtensions(
      SILL_CALLBACK(ProfileGetBrowserExtensionsCompletedHandler,
                    [id, found](HRESULT status, ICoreWebView2BrowserExtensionList* list) {
                      UINT count = 0;
                      if (SUCCEEDED(status) && list) list->get_Count(&count);
                      for (UINT i = 0; i < count; ++i) {
                        ComPtr<ICoreWebView2BrowserExtension> extension;
                        CoString own;
                        if (SUCCEEDED(list->GetValueAtIndex(i, extension.Out())) &&
                            SUCCEEDED(extension->get_Id(own.Out())) && ToUtf8(own.c_str()) == id) {
                          found(extension.get());
                          return;
                        }
                      }
                      found(nullptr);
                    })
          .get());
  if (FAILED(result)) found(nullptr);
}

}  // namespace

bool HasExtensions(const StoreHandle& store) { return static_cast<bool>(ProfileOf(store)); }

bool AddExtension(const StoreHandle& store, const std::wstring& folder,
                  std::function<void(std::optional<std::string> id)> done) {
  const auto profile = ProfileOf(store);
  if (!profile) return false;
  const HRESULT result = profile->AddBrowserExtension(
      folder.c_str(), SILL_CALLBACK(ProfileAddBrowserExtensionCompletedHandler,
                                    [done = std::move(done)](
                                        HRESULT status, ICoreWebView2BrowserExtension* extension) {
                                      std::optional<std::string> id;
                                      CoString own;
                                      if (SUCCEEDED(status) && extension) {
                                        if (SUCCEEDED(extension->get_Id(own.Out()))) {
                                          id = ToUtf8(own.c_str());
                                        } else {
                                          // Not left to run where nothing lists it.
                                          extension->Remove(nullptr);
                                        }
                                      }
                                      done(std::move(id));
                                    })
                          .get());
  return SUCCEEDED(result);
}

void RemoveExtension(const StoreHandle& store, const std::string& id,
                     std::function<void(ExtensionChange)> done) {
  FindExtension(store, id, [done](ICoreWebView2BrowserExtension* extension) {
    if (!extension) {
      Report(done, ExtensionChange::kMissing);
      return;
    }
    const HRESULT result = extension->Remove(
        SILL_CALLBACK(BrowserExtensionRemoveCompletedHandler, [done](HRESULT status) {
          Report(done, SUCCEEDED(status) ? ExtensionChange::kDone : ExtensionChange::kFailed);
        }).get());
    if (FAILED(result)) Report(done, ExtensionChange::kFailed);
  });
}

void EnableExtension(const StoreHandle& store, const std::string& id, bool enabled,
                     std::function<void(ExtensionChange)> done) {
  FindExtension(store, id, [enabled, done](ICoreWebView2BrowserExtension* extension) {
    if (!extension) {
      Report(done, ExtensionChange::kMissing);
      return;
    }
    const HRESULT result = extension->Enable(
        enabled, SILL_CALLBACK(BrowserExtensionEnableCompletedHandler, [done](HRESULT status) {
                   Report(done,
                          SUCCEEDED(status) ? ExtensionChange::kDone : ExtensionChange::kFailed);
                 }).get());
    if (FAILED(result)) Report(done, ExtensionChange::kFailed);
  });
}

bool SetTracking(const StoreHandle& store, bool strict) {
  if (!store) return false;
  const auto profile3 = SILL_AS(store->profile, ICoreWebView2Profile3);
  return profile3 && SUCCEEDED(profile3->put_PreferredTrackingPreventionLevel(
                         strict ? COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_STRICT
                                : COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_BALANCED));
}

}  // namespace sill
