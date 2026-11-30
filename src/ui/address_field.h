// The one text field. A native edit control, so IME, clipboard and screen readers work as usual.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class AddressField {
 public:
  struct Callbacks {
    std::function<void(std::wstring)> on_submit;
    std::function<void()> on_cancel;
  };

  AddressField() = default;
  ~AddressField();
  AddressField(const AddressField&) = delete;
  AddressField& operator=(const AddressField&) = delete;

  bool Create(HWND parent, HINSTANCE instance, Painter& painter, Callbacks callbacks);
  void SetTheme(const Theme& theme);

  // Centred on a blank page; near the top when it covers a page.
  void Show(const RECT& page, UINT dpi, bool over_page, const std::wstring& text);
  void Layout(const RECT& page, UINT dpi);
  void Hide();
  void Focus();
  bool visible() const { return visible_; }
  bool over_page() const { return over_page_; }
  bool HasFocus() const { return edit_ && GetFocus() == edit_; }

 private:
  static LRESULT CALLBACK FrameProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  static LRESULT CALLBACK EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnEditMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void Paint();
  void Submit();

  HWND frame_ = nullptr;
  HWND edit_ = nullptr;
  WNDPROC edit_proc_ = nullptr;
  HFONT font_ = nullptr;
  HBRUSH surface_brush_ = nullptr;
  UINT dpi_ = 0;
  Painter* painter_ = nullptr;
  Theme theme_;
  Callbacks callbacks_;
  bool visible_ = false;
  bool over_page_ = false;
};

}  // namespace sill
