// What a site was allowed or refused, as the engine keeps it.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "engine/com.h"
#include "engine/engine_store.h"

namespace sill {

// What a site can ask for. The numbers are those of the engine, so a stored one stays valid.
enum class PermissionKind : int {
  kUnknown = 0,
  kMicrophone,
  kCamera,
  kGeolocation,
  kNotifications,
  kOtherSensors,
  kClipboardRead,
  kMultipleAutomaticDownloads,
  kFileReadWrite,
  kAutoplay,
  kLocalFonts,
  kMidiSystemExclusiveMessages,
  kWindowManagement,
  kPersistentStorage,
};

PermissionKind ToPermissionKind(COREWEBVIEW2_PERMISSION_KIND kind);
COREWEBVIEW2_PERMISSION_KIND ToEngineKind(PermissionKind kind);

struct SitePermission {
  std::wstring origin;
  std::wstring name;
  PermissionKind kind{};
  bool allowed = false;
};

// What a site wants, after its name: "use your camera". Null for those that are left to the engine.
const wchar_t* PermissionWish(PermissionKind kind);

// Of the profile of the page. Not called when the engine cannot tell.
void ListPermissions(const StoreHandle& store,
                     std::function<void(std::vector<SitePermission>)> done);
void ForgetPermission(const StoreHandle& store, const SitePermission& permission,
                      std::function<void()> done);

}  // namespace sill
