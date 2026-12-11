// The permission kinds of the WebView2 engine.
#pragma once

#include "engine/permissions.h"
#include "engine/webview2/com.h"

namespace sill {

PermissionKind ToPermissionKind(COREWEBVIEW2_PERMISSION_KIND kind);
COREWEBVIEW2_PERMISSION_KIND ToEngineKind(PermissionKind kind);

}  // namespace sill
