#include "ui/linux/address_field.h"

#include <algorithm>
#include <cstdlib>

#include "ui/linux/theme.h"
#include "ui/metrics.h"

// Last: the X11 headers define macros with common names.
#include <X11/keysym.h>

namespace sill {
namespace {

constexpr int kPagePadding = 22;
constexpr int kBlinks = 16;  // half-periods, then the caret stays lit and no timer runs
constexpr int kMultiClickMs = 400;
constexpr int kMultiClickPixels = 4;
constexpr wchar_t kDefaultHint[] = L"Search or type an address";

int Scale(int value, int dpi) { return (value * dpi + 48) / 96; }

}  // namespace

AddressField::AddressField(Painter& painter) : painter_(&painter), hint_(kDefaultHint) {}

void AddressField::SetHint(std::wstring hint, int size_px) {
  hint_ = hint.empty() ? std::wstring(kDefaultHint) : std::move(hint);
  hint_size_ = size_px;
  if (visible_) {
    hint_line_ = painter_->Line(
        hint_, hint_size_ > 0 ? static_cast<float>(Scale(hint_size_, dpi_)) : Size());
  }
}

float AddressField::Size() const { return static_cast<float>(Scale(in_column_ ? 14 : 16, dpi_)); }

void AddressField::Show(const Rect& area, int dpi, bool in_column, const std::wstring& text) {
  visible_ = true;
  in_column_ = in_column;
  given_ = text;
  editor_.SetText(given_);
  editor_.SelectAll();
  scroll_ = 0;
  selecting_ = false;
  clicks_ = 0;
  Layout(area, dpi);
  Changed();
}

void AddressField::Layout(const Rect& area, int dpi) {
  if (!visible_) return;
  dpi_ = dpi;
  box_ = area;
  if (!in_column_) {
    const int height = Scale(metrics::kFieldHeight, dpi);
    const int width =
        std::max(0, std::min(Scale(metrics::kFieldMaxWidth, dpi), area.width() - Scale(48, dpi)));
    const int x = area.left + (area.width() - width) / 2;
    const int y = area.top + std::max(0, (area.height() - height) * 2 / 5);
    box_ = {x, y, x + width, y + height};
  }
  line_ = TextLine();
  hint_line_ =
      painter_->Line(hint_, hint_size_ > 0 ? static_cast<float>(Scale(hint_size_, dpi_)) : Size());
  Refresh();
}

int AddressField::Radius() const {
  return Scale(in_column_ ? metrics::kRadius : metrics::kFieldRadius, dpi_);
}

Rect AddressField::TextRect() const {
  const int padding = Scale(in_column_ ? metrics::kRowLead : kPagePadding, dpi_);
  return {box_.left + padding, box_.top, box_.right - padding, box_.bottom};
}

bool AddressField::Contains(Point point) const {
  return visible_ && point.x >= box_.left && point.x < box_.right && point.y >= box_.top &&
         point.y < box_.bottom;
}

size_t AddressField::IndexAt(Point point) const {
  const float x = static_cast<float>(point.x - TextRect().left) + scroll_;
  return std::min(line_.IndexAt(x), editor_.text().size());
}

void AddressField::Refresh() {
  if (!line_.valid() || line_text_ != editor_.text()) {
    line_text_ = editor_.text();
    line_ = painter_->Line(line_text_, Size());
  }
  // The same rule as the field of Windows: the caret stays in sight, and a selection of everything
  // shows the start.
  const float caret = line_.XOf(editor_.caret());
  const float room = static_cast<float>(TextRect().width());
  float scroll = std::min(scroll_, std::max(0.0f, line_.width - room));
  if (editor_.selection_start() == 0 && editor_.selection_end() == editor_.text().size()) {
    scroll = 0;
  } else if (caret - scroll > room) {
    scroll = caret - room;
  } else if (caret < scroll) {
    scroll = caret;
  }
  scroll_ = scroll;
}

void AddressField::Changed() {
  caret_on_ = true;
  blinks_left_ = kBlinks;
  if (callbacks_.on_changed) callbacks_.on_changed();
}

void AddressField::SetFocused(bool focused) {
  if (focused_ == focused) return;
  focused_ = focused;
  selecting_ = false;
  Changed();
}

bool AddressField::Blink() {
  if (!visible_ || !focused_ || blinks_left_ <= 0) {
    caret_on_ = true;
    return false;
  }
  --blinks_left_;
  caret_on_ = !caret_on_;
  return blinks_left_ > 0;
}

void AddressField::Paint(Painter& painter) const {
  if (!visible_) return;
  const auto radius = static_cast<float>(Radius());
  if (in_column_) {
    painter.FillRound(box_, radius, kTheme.surface);
  } else {
    painter.FillRound(box_, radius, kTheme.field);
    painter.StrokeRound(box_, radius, kTheme.field_border);
  }
  const Rect inner = TextRect();
  painter.PushClip(inner);
  const float origin = static_cast<float>(inner.left) - scroll_;
  const float middle = static_cast<float>(box_.top + box_.bottom) / 2;
  const float half = line_.height / 2 + static_cast<float>(Scale(1, dpi_));
  if (editor_.text().empty()) {
    painter.DrawLine(hint_line_, static_cast<float>(inner.left), middle, kTheme.text_faint);
  } else {
    if (editor_.HasSelection() && focused_) {
      painter.FillRoundF(origin + line_.XOf(editor_.selection_start()), middle - half,
                         origin + line_.XOf(editor_.selection_end()), middle + half,
                         static_cast<float>(Scale(4, dpi_)), kTheme.selection);
    }
    painter.DrawLine(line_, origin, middle, kTheme.text);
  }
  if (caret_on_ && focused_ && !editor_.HasSelection()) {
    const float x = origin + line_.XOf(editor_.caret());
    const float width = static_cast<float>(dpi_) / 96 * 1.5f;
    painter.FillRoundF(x, middle - half, x + width, middle + half, width / 2, kTheme.text);
  }
  painter.PopClip();
}

void AddressField::OnMouseDown(Point point, bool shift, unsigned long time) {
  if (!visible_) return;
  if (!focused_) {
    // The click that gives the focus selects everything, and starts no count of clicks.
    focused_ = true;
    editor_.SelectAll();
    selecting_ = false;
    clicks_ = 0;
    Refresh();
    Changed();
    return;
  }
  const bool again = clicks_ > 0 && time - click_time_ <= kMultiClickMs &&
                     std::abs(point.x - click_point_.x) <= kMultiClickPixels &&
                     std::abs(point.y - click_point_.y) <= kMultiClickPixels;
  clicks_ = again ? clicks_ + 1 : 1;
  click_time_ = time;
  click_point_ = point;
  const size_t index = IndexAt(point);
  switch ((clicks_ - 1) % 3) {
    case 0:
      anchor_ = shift ? editor_.anchor() : index;
      editor_.Select(anchor_, index);
      selecting_ = true;
      break;
    case 1:
      editor_.SelectWord(index);
      break;
    default:
      editor_.SelectAll();
      break;
  }
  Refresh();
  Changed();
}

void AddressField::OnMouseDrag(Point point) {
  if (!selecting_) return;
  editor_.Select(anchor_, IndexAt(point));
  Refresh();
  Changed();
}

bool AddressField::OnKey(unsigned long keysym, bool ctrl, bool shift) {
  if (!visible_ || !focused_) return false;
  using Motion = LineEditor::Motion;
  switch (keysym) {
    case XK_Left:
    case XK_KP_Left:
      editor_.Move(ctrl ? Motion::kWordLeft : Motion::kLeft, shift);
      break;
    case XK_Right:
    case XK_KP_Right:
      editor_.Move(ctrl ? Motion::kWordRight : Motion::kRight, shift);
      break;
    case XK_Home:
    case XK_KP_Home:
      editor_.Move(Motion::kHome, shift);
      break;
    case XK_End:
    case XK_KP_End:
      editor_.Move(Motion::kEnd, shift);
      break;
    case XK_BackSpace:
      if (ctrl) {
        editor_.BackspaceWord();
      } else {
        editor_.Backspace();
      }
      break;
    case XK_Delete:
    case XK_KP_Delete:
      if (shift && !ctrl) return Cut();
      if (ctrl) {
        editor_.DeleteWord();
      } else {
        editor_.Delete();
      }
      break;
    case XK_Insert:
    case XK_KP_Insert:
      if (ctrl && !shift) return Copy();
      if (shift && !ctrl) return Paste();
      return false;
    case XK_c:
    case XK_C:
      if (!ctrl) return false;
      return Copy();
    case XK_x:
    case XK_X:
      if (!ctrl) return false;
      return Cut();
    case XK_v:
    case XK_V:
      if (!ctrl) return false;
      return Paste();
    case XK_a:
    case XK_A:
      if (!ctrl) return false;
      editor_.SelectAll();
      break;
    case XK_z:
    case XK_Z:
      if (!ctrl) return false;
      if (shift) {
        editor_.Redo();
      } else {
        editor_.Undo();
      }
      break;
    case XK_y:
    case XK_Y:
      if (!ctrl) return false;
      editor_.Redo();
      break;
    case XK_Return:
    case XK_KP_Enter:
      if (callbacks_.on_submit) callbacks_.on_submit(editor_.text());
      return true;
    case XK_Escape:
      editor_.SetText(given_);
      Refresh();
      Changed();
      if (callbacks_.on_cancel) callbacks_.on_cancel();
      return true;
    default:
      return false;
  }
  Refresh();
  Changed();
  return true;
}

// Copying leaves the text and the selection as they are, and with no selection it does nothing.
bool AddressField::Copy() {
  if (editor_.HasSelection() && callbacks_.on_copy) callbacks_.on_copy(editor_.Selected());
  return true;
}

// Copy and delete, a single undo step.
bool AddressField::Cut() {
  if (!editor_.HasSelection()) return true;
  if (callbacks_.on_copy) callbacks_.on_copy(editor_.Selected());
  editor_.Delete();
  Refresh();
  Changed();
  return true;
}

bool AddressField::Paste() {
  if (callbacks_.on_paste) callbacks_.on_paste();
  return true;
}

void AddressField::OnText(const std::wstring& text) {
  if (!visible_ || !focused_) return;
  if (editor_.Insert(text)) {
    Refresh();
    Changed();
  }
}

}  // namespace sill
