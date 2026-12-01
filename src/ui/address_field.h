// The one text field. A native edit control, out of sight, takes the keys, so dead keys, IME, undo
// and the clipboard work as everywhere else. What is seen is drawn by the main window.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "core/motion.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class AddressField {
 public:
  struct Callbacks {
    std::function<void(std::wstring)> on_submit;
    std::function<void()> on_cancel;
    std::function<bool(UINT key)> on_key;  // an arrow; true when it was used
    std::function<void(const std::wstring& text)>
        on_text;                       // the text is another one, perhaps empty
    std::function<void()> on_typed;    // the text is another one
    std::function<void()> on_changed;  // something to repaint, perhaps moving
  };
  struct Content {
    std::wstring text;
    std::wstring copied;   // what copying the whole text gives, when it was not edited
    std::wstring resting;  // what stood centred in the row before, in the column
  };

  AddressField() = default;
  ~AddressField();
  AddressField(const AddressField&) = delete;
  AddressField& operator=(const AddressField&) = delete;

  bool Create(HWND parent, HINSTANCE instance, Painter& painter, Callbacks callbacks);
  void SetTheme(const Theme& theme) { theme_ = theme; }

  // In the column, `area` is the address row, which the field replaces. Otherwise `area` is a blank
  // page, and the field sits in the middle of it.
  void Show(const RECT& area, UINT dpi, bool in_column, Content content);
  void Layout(const RECT& area, UINT dpi);
  void Hide();
  void Focus() { SetFocus(edit_); }

  void Paint(Painter& painter) const;
  bool Step(float seconds);  // true while something moves
  void SnapMotion();
  bool Blink();  // false once the caret has blinked long enough

  bool Contains(POINT point) const { return visible_ && PtInRect(&box_, point); }
  void OnMouseDown(POINT point);
  void OnDoubleClick(POINT point);
  void OnMouseDrag(POINT point);
  void OnMouseUp() { selecting_ = false; }
  bool HasSelection() const { return selection_start_ != selection_end_; }
  // A command of a menu, such as WM_COPY.
  void Edit(UINT message, WPARAM wparam = 0, LPARAM lparam = 0) {
    SendMessageW(edit_, message, wparam, lparam);
    Refresh();
  }

  const RECT& box() const { return box_; }
  bool visible() const { return visible_; }
  bool in_column() const { return in_column_; }
  bool selecting() const { return selecting_; }
  bool HasFocus() const { return edit_ && GetFocus() == edit_; }

 private:
  static LRESULT CALLBACK EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnEditMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void Refresh();  // reads what the control holds now
  void Select(size_t anchor, size_t caret);
  void SelectWord(size_t index);
  void DeleteWordBack();
  bool CopyAll() const;  // true when it handled the copy
  void PlaceIme() const;
  TextStyle Style() const { return in_column_ ? TextStyle::kBody : TextStyle::kField; }
  int Radius() const;
  RECT TextRect() const;
  float XOf(size_t index) const;
  size_t IndexAt(POINT point) const;

  HWND parent_ = nullptr;
  HWND edit_ = nullptr;
  WNDPROC edit_proc_ = nullptr;
  Painter* painter_ = nullptr;
  Callbacks callbacks_;
  Theme theme_;
  UINT dpi_ = 96;
  RECT box_{};
  bool visible_ = false;
  bool in_column_ = false;
  bool refreshing_ = false;
  bool opening_ = false;

  Content content_;
  std::wstring text_;
  TextLine line_;
  size_t selection_start_ = 0;
  size_t selection_end_ = 0;
  size_t caret_ = 0;
  bool selecting_ = false;
  size_t anchor_ = 0;
  DWORD double_click_time_ = 0;

  Spring slide_;   // the text, from where the resting address stood
  Spring scroll_;  // a text longer than the field
  Spring caret_x_;
  Spring left_;
  Spring right_;
  Fade selected_;
  Fade shown_;
  bool caret_on_ = true;
  int blinks_left_ = 0;
};

}  // namespace sill
