#include "ui/theme.h"

namespace sill {
namespace {

bool PersonalizeFlag(const wchar_t* name) {
  DWORD value = 1;
  DWORD size = sizeof(value);
  RegGetValueW(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", name,
               RRF_RT_REG_DWORD, nullptr, &value, &size);
  return value != 0;
}
}  // namespace

Theme Theme::From(ThemeChoice choice, bool glass) {
  Theme t;
  t.dark = choice == ThemeChoice::kSystem ? !PersonalizeFlag(L"AppsUseLightTheme")
                                          : choice == ThemeChoice::kDark;
  // Greys only: what stands out is the page.
  if (t.dark) {
    t.tint = Color(22, 22, 22, 96);
    t.surface = Color(255, 255, 255, 11);
    t.hover = Color(255, 255, 255, 11);
    t.selected = Color(255, 255, 255, 21);
    t.divider = Color(255, 255, 255, 24);
    t.text = RGB(237, 237, 237);
    t.text_muted = Color(255, 255, 255, 140);
    t.text_faint = Color(255, 255, 255, 72);
    t.solid = RGB(28, 28, 28);
    t.field = RGB(38, 38, 38);
    t.field_border = RGB(58, 58, 58);
    t.selection = Color(255, 255, 255, 36);
  } else {
    t.tint = Color(255, 255, 255, 120);
    t.surface = Color(0, 0, 0, 9);
    t.hover = Color(0, 0, 0, 9);
    t.selected = Color(0, 0, 0, 17);
    t.divider = Color(0, 0, 0, 23);
    t.text = RGB(23, 23, 23);
    t.text_muted = Color(0, 0, 0, 140);
    t.text_faint = Color(0, 0, 0, 72);
    t.solid = RGB(255, 255, 255);
    t.field = RGB(255, 255, 255);
    t.field_border = RGB(226, 226, 226);
    t.selection = Color(0, 0, 0, 31);
  }  // Windows would replace the backdrop with a plain grey.
  if (!glass || !PersonalizeFlag(L"EnableTransparency")) t.tint = t.solid;
  return t;
}

}  // namespace sill
