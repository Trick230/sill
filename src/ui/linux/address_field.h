// The address field of the Linux interface, drawn and edited by Sill: the text is a LineEditor, the
// keys come from the window. Looks as ui/address_field.cpp does, without the motion.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <utility>

#include "core/geometry.h"
#include "core/line_editor.h"
#include "ui/linux/painter.h"

namespace sill {

class AddressField {
 public:
  struct Callbacks {
    std::function<void(std::wstring)> on_submit;
    std::function<void()> on_cancel;
    std::function<void()> on_changed;           // something to repaint, and the caret to restart
    std::function<void(std::wstring)> on_copy;  // the selected text
    std::function<void()> on_paste;             // asks for the clipboard, which comes to OnText
  };

  explicit AddressField(Painter& painter);
  AddressField(const AddressField&) = delete;
  AddressField& operator=(const AddressField&) = delete;

  void SetCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }
  // What shows while the text is empty; empty for the usual one. `size_px` is the em at 96 dpi, or
  // 0 for the field's own.
  void SetHint(std::wstring hint, int size_px = 0);

  // In a row, `area` is the row, which the field fills. Otherwise `area` is a blank page, and the
  // field sits in the middle of it. The text is selected; Escape brings it back.
  void Show(const Rect& area, int dpi, bool in_column, const std::wstring& text);
  void Layout(const Rect& area, int dpi);
  void Paint(Painter& painter) const;

  void SetFocused(bool focused);
  bool focused() const { return focused_; }
  bool Contains(Point point) const;
  const std::wstring& text() const { return editor_.text(); }

  // `time` is in milliseconds, as the events of the window have it.
  void OnMouseDown(Point point, bool shift, unsigned long time);
  void OnMouseDrag(Point point);
  void OnMouseUp() { selecting_ = false; }
  // True when the key was used. `keysym` is an X11 one.
  bool OnKey(unsigned long keysym, bool ctrl, bool shift);
  void OnText(const std::wstring& text);

  // For the timer of the caret, every half period: false when it should not be called again.
  bool Blink();

 private:
  float Size() const;
  Rect TextRect() const;
  int Radius() const;
  size_t IndexAt(Point point) const;
  // After the text or the selection changed: lays the line out again, scrolls, restarts the blink.
  void Refresh();
  void Changed();
  // Keys of the clipboard: true, the key is used.
  bool Copy();
  bool Cut();
  bool Paste();

  Painter* painter_;
  Callbacks callbacks_;
  LineEditor editor_{32768};
  std::wstring given_;  // what Show was given
  std::wstring hint_;
  int hint_size_ = 0;
  TextLine line_;
  TextLine hint_line_;
  std::wstring line_text_;  // what line_ shows
  Rect box_;
  int dpi_ = 96;
  bool visible_ = false;
  bool in_column_ = false;
  bool focused_ = false;
  float scroll_ = 0;

  bool selecting_ = false;
  size_t anchor_ = 0;  // where a drag started
  int clicks_ = 0;
  unsigned long click_time_ = 0;
  Point click_point_;

  bool caret_on_ = true;
  int blinks_left_ = 0;
};

}  // namespace sill
