#include "engine/permissions.h"

#include <algorithm>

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

}  // namespace

const wchar_t* PermissionWish(PermissionKind kind) {
  const Kind* known = Find(kind);
  return known ? known->wish : nullptr;
}

const wchar_t* PermissionName(PermissionKind kind) {
  const Kind* known = Find(kind);
  return known ? known->name : nullptr;
}

}  // namespace sill
