#include "engine/permissions.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

struct Kind {
  COREWEBVIEW2_PERMISSION_KIND kind;
  const wchar_t* name;
  const wchar_t* wish;
};

constexpr Kind kKinds[] = {
    {COREWEBVIEW2_PERMISSION_KIND_MICROPHONE, L"Microphone", L"use your microphone"},
    {COREWEBVIEW2_PERMISSION_KIND_CAMERA, L"Camera", L"use your camera"},
    {COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION, L"Location", L"know where you are"},
    {COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS, L"Notifications", L"show notifications"},
    {COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ, L"Clipboard", L"see what you copied"},
    {COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS, L"Several downloads",
     L"download several files"},
    {COREWEBVIEW2_PERMISSION_KIND_FILE_READ_WRITE, L"Files", L"change files on this PC"},
    {COREWEBVIEW2_PERMISSION_KIND_LOCAL_FONTS, L"Fonts", L"see the fonts of this PC"},
    {COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES, L"MIDI devices",
     L"control your MIDI devices"},
    {COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT, L"Windows",
     L"place windows on all your screens"},
};

const Kind* Find(COREWEBVIEW2_PERMISSION_KIND kind) {
  const auto* it = std::ranges::find(kKinds, kind, &Kind::kind);
  return it == std::end(kKinds) ? nullptr : it;
}

ComPtr<ICoreWebView2Profile4> ProfileOf(ICoreWebView2* view) {
  const auto view13 = SILL_AS(ComPtr<ICoreWebView2>::Share(view), ICoreWebView2_13);
  ComPtr<ICoreWebView2Profile> profile;
  if (!view13 || FAILED(view13->get_Profile(profile.Out()))) return {};
  return SILL_AS(profile, ICoreWebView2Profile4);
}

}  // namespace

const wchar_t* PermissionWish(COREWEBVIEW2_PERMISSION_KIND kind) {
  const Kind* known = Find(kind);
  return known ? known->wish : nullptr;
}

void ListPermissions(ICoreWebView2* view, std::function<void(std::vector<SitePermission>)> done) {
  const auto profile = ProfileOf(view);
  if (!profile) return;
  profile->GetNonDefaultPermissionSettings(
      SILL_CALLBACK(GetNonDefaultPermissionSettingsCompletedHandler,
                    [done = std::move(done)](HRESULT status,
                                             ICoreWebView2PermissionSettingCollectionView* list) {
                      if (FAILED(status) || !list) return;
                      std::vector<SitePermission> out;
                      UINT32 count = 0;
                      list->get_Count(&count);
                      for (UINT32 i = 0; i < count; ++i) {
                        ComPtr<ICoreWebView2PermissionSetting> setting;
                        CoString origin;
                        SitePermission one;
                        COREWEBVIEW2_PERMISSION_STATE state{};
                        if (FAILED(list->GetValueAtIndex(i, setting.Out())) ||
                            FAILED(setting->get_PermissionKind(&one.kind)) ||
                            FAILED(setting->get_PermissionState(&state)) ||
                            FAILED(setting->get_PermissionOrigin(origin.Out()))) {
                          continue;
                        }
                        const Kind* known = Find(one.kind);
                        if (!known || state == COREWEBVIEW2_PERMISSION_STATE_DEFAULT) continue;
                        one.origin = origin.c_str();
                        one.name = known->name;
                        one.allowed = state == COREWEBVIEW2_PERMISSION_STATE_ALLOW;
                        out.push_back(std::move(one));
                      }
                      done(std::move(out));
                    })
          .get());
}

void ForgetPermission(ICoreWebView2* view, const SitePermission& permission,
                      std::function<void()> done) {
  const auto profile = ProfileOf(view);
  if (!profile) return;
  profile->SetPermissionState(
      permission.kind, permission.origin.c_str(), COREWEBVIEW2_PERMISSION_STATE_DEFAULT,
      SILL_CALLBACK(SetPermissionStateCompletedHandler, [done = std::move(done)](HRESULT) {
        done();
      }).get());
}

}  // namespace sill
