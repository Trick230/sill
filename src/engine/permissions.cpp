#include "engine/permissions.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

struct Kind {
  PermissionKind kind;
  const wchar_t* name;
  const wchar_t* wish;
};

constexpr Kind kKinds[] = {
    {PermissionKind::kMicrophone, L"Microphone", L"use your microphone"},
    {PermissionKind::kCamera, L"Camera", L"use your camera"},
    {PermissionKind::kGeolocation, L"Location", L"know where you are"},
    {PermissionKind::kNotifications, L"Notifications", L"show notifications"},
    {PermissionKind::kClipboardRead, L"Clipboard", L"see what you copied"},
    {PermissionKind::kMultipleAutomaticDownloads, L"Several downloads", L"download several files"},
    {PermissionKind::kFileReadWrite, L"Files", L"change files on this PC"},
    {PermissionKind::kLocalFonts, L"Fonts", L"see the fonts of this PC"},
    {PermissionKind::kMidiSystemExclusiveMessages, L"MIDI devices", L"control your MIDI devices"},
    {PermissionKind::kWindowManagement, L"Windows", L"place windows on all your screens"},
};

const Kind* Find(PermissionKind kind) {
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

static_assert(static_cast<int>(PermissionKind::kUnknown) ==
              COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION);
static_assert(static_cast<int>(PermissionKind::kMicrophone) ==
              COREWEBVIEW2_PERMISSION_KIND_MICROPHONE);
static_assert(static_cast<int>(PermissionKind::kCamera) == COREWEBVIEW2_PERMISSION_KIND_CAMERA);
static_assert(static_cast<int>(PermissionKind::kGeolocation) ==
              COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION);
static_assert(static_cast<int>(PermissionKind::kNotifications) ==
              COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS);
static_assert(static_cast<int>(PermissionKind::kOtherSensors) ==
              COREWEBVIEW2_PERMISSION_KIND_OTHER_SENSORS);
static_assert(static_cast<int>(PermissionKind::kClipboardRead) ==
              COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ);
static_assert(static_cast<int>(PermissionKind::kMultipleAutomaticDownloads) ==
              COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS);
static_assert(static_cast<int>(PermissionKind::kFileReadWrite) ==
              COREWEBVIEW2_PERMISSION_KIND_FILE_READ_WRITE);
static_assert(static_cast<int>(PermissionKind::kAutoplay) == COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY);
static_assert(static_cast<int>(PermissionKind::kLocalFonts) ==
              COREWEBVIEW2_PERMISSION_KIND_LOCAL_FONTS);
static_assert(static_cast<int>(PermissionKind::kMidiSystemExclusiveMessages) ==
              COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES);
static_assert(static_cast<int>(PermissionKind::kWindowManagement) ==
              COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT);
static_assert(static_cast<int>(PermissionKind::kPersistentStorage) ==
              COREWEBVIEW2_PERMISSION_KIND_PERSISTENT_STORAGE);

PermissionKind ToPermissionKind(COREWEBVIEW2_PERMISSION_KIND kind) {
  const int value = static_cast<int>(kind);
  const bool known = value >= static_cast<int>(PermissionKind::kUnknown) &&
                     value <= static_cast<int>(PermissionKind::kPersistentStorage);
  return known ? static_cast<PermissionKind>(value) : PermissionKind::kUnknown;
}

COREWEBVIEW2_PERMISSION_KIND ToEngineKind(PermissionKind kind) {
  return static_cast<COREWEBVIEW2_PERMISSION_KIND>(static_cast<int>(kind));
}

const wchar_t* PermissionWish(PermissionKind kind) {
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
                        COREWEBVIEW2_PERMISSION_KIND engine_kind{};
                        COREWEBVIEW2_PERMISSION_STATE state{};
                        if (FAILED(list->GetValueAtIndex(i, setting.Out())) ||
                            FAILED(setting->get_PermissionKind(&engine_kind)) ||
                            FAILED(setting->get_PermissionState(&state)) ||
                            FAILED(setting->get_PermissionOrigin(origin.Out()))) {
                          continue;
                        }
                        one.kind = ToPermissionKind(engine_kind);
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
      ToEngineKind(permission.kind), permission.origin.c_str(),
      COREWEBVIEW2_PERMISSION_STATE_DEFAULT,
      SILL_CALLBACK(SetPermissionStateCompletedHandler, [done = std::move(done)](HRESULT) {
        done();
      }).get());
}

}  // namespace sill
