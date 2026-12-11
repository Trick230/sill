// The permission kinds of the WebView2 engine.
#pragma once

#include "engine/com.h"
#include "engine/permissions.h"

namespace sill {

PermissionKind ToPermissionKind(COREWEBVIEW2_PERMISSION_KIND kind);
COREWEBVIEW2_PERMISSION_KIND ToEngineKind(PermissionKind kind);

}  // namespace sill
