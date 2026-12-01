// What a site was allowed or refused, as the engine keeps it.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "engine/com.h"

namespace sill {

struct SitePermission {
  std::wstring origin;
  std::wstring name;
  COREWEBVIEW2_PERMISSION_KIND kind{};
  bool allowed = false;
};

// What a site wants, after its name: "use your camera". Null for those that are left to the engine.
const wchar_t* PermissionWish(COREWEBVIEW2_PERMISSION_KIND kind);

// Of the profile of the page. Not called when the engine cannot tell.
void ListPermissions(ICoreWebView2* view, std::function<void(std::vector<SitePermission>)> done);
void ForgetPermission(ICoreWebView2* view, const SitePermission& permission,
                      std::function<void()> done);

}  // namespace sill
