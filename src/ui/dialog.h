// A question over the page, with its fields and buttons. A window of its own, since the pages cover
// everything that the main one draws.
#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "core/question.h"
#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/menu.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class Dialog {
 public:
  explicit Dialog(Painter& painter) : painter_(painter) {}
  ~Dialog();
  Dialog(const Dialog&) = delete;
  Dialog& operator=(const Dialog&) = delete;

  bool Create(HWND owner, HINSTANCE instance);
  // At the top of the `page`, which is of the screen. `done` is called once, unless it is hidden
  // before. With `focus` it is where the keys go.
  void Show(Question question, const RECT& page, UINT dpi, const Theme& theme, bool motion,
            bool focus, QuestionDone done);
  void MoveTo(const RECT& page, UINT dpi);
  void Hide();  // not answered
  void Focus();
  bool visible() const { return visible_; }
  bool urgent() const { return question_.urgent; }
  bool HasFocus() const;

 private:
  enum class Part { kNone, kField, kChoice, kCheck, kButton, kClose, kList };
  struct Spot {
    Part part = Part::kNone;
    size_t index = 0;
    bool operator==(const Spot&) const = default;
  };

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  static LRESULT CALLBACK EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnEditColor(HDC dc);
  bool OnKey(UINT key, bool repeated);
  // Too soon for it to have been meant for what is shown.
  bool IsFresh() const;
  void OnFrame();
  void SetHover(Spot spot);
  void OnHoverFrame();
  uint64_t KeyOf(Spot spot) const;  // of its fade, 0 for none
  void Arrange();
  void PlaceFields();
  void PaintLabel(HWND edit);
  void MakeFields();
  void DropFields();
  void OpenList(size_t field);  // of its options
  void SetFocusSpot(Spot spot);
  void StepFocus(int step);
  std::vector<Spot> Stops() const;  // in the order of Tab
  void Click(Spot spot);
  std::vector<AccessibleItem> AccessibleItems() const;
  void Finish(std::optional<Answer> answer);
  Spot HitTest(POINT point) const;
  int ButtonWidth(size_t index) const;
  int TextHeight() const;  // whole
  int TextRoom() const;    // what there is for it
  int FieldsTop() const;
  int ChoicesTop() const;
  int CheckTop() const;
  int ButtonsTop() const;
  int Height() const;
  RECT FieldRect(size_t index) const;
  RECT ListRect(size_t index) const;  // the button of its list, at the end of the field
  RECT ChoiceRect(size_t index) const;
  RECT CheckRect() const;
  RECT ButtonRect(size_t index) const;
  RECT CloseRect() const;
  void Paint();
  void PaintButton(size_t index);
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  HINSTANCE instance_ = nullptr;
  Question question_;
  QuestionDone done_;
  TextLine text_;
  std::vector<HWND> fields_;
  std::vector<HWND> labels_;    // of the fields, for screen readers
  std::unique_ptr<Menu> list_;  // made at the first one, and kept
  uint64_t list_gone_at_ = 0;
  bool list_closed_ = false;  // by the press that is on now
  HFONT font_ = nullptr;
  HBRUSH brush_ = nullptr;
  Theme theme_;
  UINT dpi_ = 96;
  RECT page_{};
  Spot hover_;
  Spot pressed_;
  Spot focus_;
  bool show_focus_ = false;  // once Tab was used
  size_t choice_ = 0;
  bool checked_ = false;
  int scroll_ = 0;
  std::unique_ptr<Accessible> accessible_;
  bool visible_ = false;
  bool tracking_ = false;
  float shown_ = 0;  // from 0 to 1, as it comes
  LONGLONG last_frame_ = 0;
  uint64_t shown_at_ = 0;
  bool motion_ = false;
  HoverFades fades_;
  LONGLONG hover_tick_ = 0;  // of the last step of the fades
};

}  // namespace sill
