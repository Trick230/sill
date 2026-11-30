#include "ui/theme.h"

namespace sill {
namespace {

bool AppsUseDarkTheme() {
  DWORD light = 1;
  DWORD size = sizeof(light);
  RegGetValueW(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
  return light == 0;
}

}  // namespace

Theme Theme::System() {
  Theme t;
  t.dark = AppsUseDarkTheme();
  if (t.dark) {
    t.background = RGB(28, 28, 30);
    t.surface = RGB(44, 44, 47);
    t.hover = RGB(40, 40, 43);
    t.selected = RGB(54, 54, 58);
    t.border = RGB(66, 66, 70);
    t.divider = RGB(44, 44, 47);
    t.text = RGB(236, 236, 238);
    t.text_muted = RGB(150, 150, 156);
  } else {
    t.background = RGB(243, 243, 245);
    t.surface = RGB(255, 255, 255);
    t.hover = RGB(233, 233, 236);
    t.selected = RGB(255, 255, 255);
    t.border = RGB(214, 214, 219);
    t.divider = RGB(224, 224, 228);
    t.text = RGB(28, 28, 30);
    t.text_muted = RGB(112, 112, 118);
  }
  return t;
}

}  // namespace sill
