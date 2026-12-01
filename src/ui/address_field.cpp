#include "ui/address_field.h"

#include <imm.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <utility>

namespace sill {
namespace {

constexpr int kEditId = 1;
constexpr int kMaxInput = 32'768;
constexpr int kPagePadding = 22;
constexpr int kBlinks = 16;     // half-periods, then the caret stays lit and no timer runs
constexpr int kAway = -10'000;  // the native control, left of the window
constexpr UINT kCheckFocus = WM_APP + 1;
constexpr SpringSpec kCaret{0.14f, 0.95f};
constexpr wchar_t kHint[] = L"Search or type an address";

bool ChangesContent(UINT message) {
  switch (message) {
    case WM_KEYDOWN:
    case WM_CHAR:
    case WM_PASTE:
    case WM_CUT:
    case WM_CLEAR:
    case WM_UNDO:
    case WM_SETTEXT:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION:
    case EM_UNDO:
    case EM_SETSEL:
    case EM_REPLACESEL:
      return true;
    default:
      return false;
  }
}

bool IsWordCharacter(wchar_t c) { return std::iswalnum(c) || c == L'_'; }

}  // namespace

AddressField::~AddressField() {
  if (edit_ && IsWindow(edit_)) SetWindowLongPtrW(edit_, GWLP_USERDATA, 0);
}

bool AddressField::Create(HWND parent, HINSTANCE instance, Painter& painter, Callbacks callbacks) {
  parent_ = parent;
  painter_ = &painter;
  callbacks_ = std::move(callbacks);
  // Right before the field, out of sight too: screen readers take its name from there.
  CreateWindowExW(0, L"STATIC", L"Address", WS_CHILD | WS_VISIBLE, kAway, 0, 100, 30, parent,
                  nullptr, instance, nullptr);
  edit_ = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, kAway, 0,
                          1000, 30, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditId)),
                          instance, nullptr);
  if (!edit_) return false;
  SendMessageW(edit_, EM_SETLIMITTEXT, kMaxInput, 0);
  SetWindowLongPtrW(edit_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  edit_proc_ = reinterpret_cast<WNDPROC>(
      SetWindowLongPtrW(edit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditProc)));
  return true;
}

void AddressField::Show(const RECT& area, UINT dpi, bool in_column, Content content) {
  in_column_ = in_column;
  visible_ = true;
  opening_ = true;
  content_ = std::move(content);
  text_ = L"\n";  // never equal, so the line is laid out again
  Layout(area, dpi);
  SetWindowTextW(edit_, content_.text.c_str());
  Select(0, content_.text.size());
  Refresh();
  opening_ = false;

  // The resting address goes from the middle to its place in the text.
  float from = 0;
  const size_t at = content_.resting.empty() ? std::wstring::npos : text_.find(content_.resting);
  if (in_column_ && at != std::wstring::npos) {
    const TextLine resting = painter_->Line(content_.resting, Style(), dpi_);
    const RECT inner = TextRect();
    const float middle = static_cast<float>(inner.right - inner.left - 0) / 2;
    from = middle - resting.width / 2 - XOf(at);
  }
  slide_.Snap(std::max(0.0f, from));
  slide_.GoTo(0);
  scroll_.Snap(0);
  // The selection grows from the left as it appears.
  left_.Snap(0);
  right_.Snap(0);
  right_.GoTo(XOf(selection_end_));
  caret_x_.Snap(XOf(caret_));
  selected_.Snap(false);
  selected_.GoTo(selection_end_ > selection_start_);
  shown_.Snap(!in_column_);
  shown_.GoTo(true);
  Focus();
}

void AddressField::Layout(const RECT& area, UINT dpi) {
  if (!visible_) return;
  dpi_ = dpi;
  box_ = area;
  if (!in_column_) {
    const int area_width = static_cast<int>(area.right - area.left);
    const int area_height = static_cast<int>(area.bottom - area.top);
    const int height = Scale(metrics::kFieldHeight, dpi);
    const int width =
        std::max(0, std::min(Scale(metrics::kFieldMaxWidth, dpi), area_width - Scale(48, dpi)));
    const int x = static_cast<int>(area.left) + (area_width - width) / 2;
    const int y = static_cast<int>(area.top) + std::max(0, (area_height - height) * 2 / 5);
    box_ = {x, y, x + width, y + height};
  }
  if (!text_.empty() && text_ != L"\n") line_ = painter_->Line(text_, Style(), dpi_);
}

void AddressField::Hide() {
  visible_ = false;
  selecting_ = false;
}

int AddressField::Radius() const {
  return Scale(in_column_ ? metrics::kRadius : metrics::kFieldRadius, dpi_);
}

RECT AddressField::TextRect() const {
  const int padding = Scale(in_column_ ? metrics::kRowLead : kPagePadding, dpi_);
  return {box_.left + padding, box_.top, box_.right - padding, box_.bottom};
}

float AddressField::XOf(size_t index) const {
  return line_.layout ? line_.XOf(static_cast<UINT32>(index)) : 0.0f;
}

size_t AddressField::IndexAt(POINT point) const {
  if (!line_.layout) return 0;
  const float x = static_cast<float>(point.x - TextRect().left) - slide_.value() + scroll_.value();
  return std::min<size_t>(line_.IndexAt(x), text_.size());
}

void AddressField::Refresh() {
  if (refreshing_) return;
  refreshing_ = true;
  const int length = GetWindowTextLengthW(edit_);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), length + 1)));
  DWORD start = 0;
  DWORD end = 0;
  SendMessageW(edit_, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
  refreshing_ = false;

  const bool same_text = text == text_;
  if (same_text && start == selection_start_ && end == selection_end_) return;
  if (!same_text) {
    text_ = std::move(text);
    line_ = painter_->Line(text_, Style(), dpi_);
    if (visible_ && !opening_ && callbacks_.on_text) callbacks_.on_text(text_);
    if (visible_ && !text_.empty() && callbacks_.on_typed) callbacks_.on_typed();
  }
  // A selection that starts grows from where the caret stood.
  if (selection_start_ == selection_end_ && end > start) {
    const float from = same_text ? XOf(caret_) : XOf(start);
    left_.Snap(from);
    right_.Snap(from);
  }
  // The control does not say at which end its caret is: it is the end that moved.
  caret_ = start != selection_start_ && end == selection_end_ ? start : end;
  selection_start_ = start;
  selection_end_ = end;

  const float caret = XOf(caret_);
  const RECT inner = TextRect();
  const float room = static_cast<float>(inner.right - inner.left);
  float scroll = std::min(scroll_.target(), std::max(0.0f, line_.width - room));
  const bool whole = start == 0 && end == text_.size();
  if (whole) {
    scroll = 0;
  } else if (caret - scroll > room) {
    scroll = caret - room;
  } else if (caret < scroll) {
    scroll = caret;
  }
  scroll_.GoTo(scroll);
  caret_x_.GoTo(caret);
  left_.GoTo(XOf(start));
  right_.GoTo(XOf(end));
  selected_.GoTo(end > start);
  caret_on_ = true;
  blinks_left_ = kBlinks;
  if (callbacks_.on_changed) callbacks_.on_changed();
}

bool AddressField::Step(float seconds) {
  slide_.Step(seconds, kGlide);
  scroll_.Step(seconds, kGlide);
  caret_x_.Step(seconds, kCaret);
  left_.Step(seconds, kGlide);
  right_.Step(seconds, kGlide);
  selected_.Step(seconds);
  shown_.Step(seconds);
  return visible_ && (slide_.moving() || scroll_.moving() || caret_x_.moving() || left_.moving() ||
                      right_.moving() || selected_.moving() || shown_.moving());
}

void AddressField::SnapMotion() {
  for (Spring* spring : {&slide_, &scroll_, &caret_x_, &left_, &right_}) {
    spring->Snap(spring->target());
  }
  selected_.Snap(selection_end_ > selection_start_);
  shown_.Snap(true);
}

bool AddressField::Blink() {
  if (!visible_ || !HasFocus() || blinks_left_ <= 0) {
    caret_on_ = true;
    return false;
  }
  --blinks_left_;
  caret_on_ = !caret_on_;
  return true;
}

void AddressField::Paint(Painter& painter) const {
  if (!visible_) return;
  const auto radius = static_cast<float>(Radius());
  if (!in_column_) {
    painter.FillRound(box_, radius, theme_.field);
    painter.StrokeRound(box_, radius, theme_.field_border);
  }
  const RECT inner = TextRect();
  painter.PushClip(inner);
  const float origin = static_cast<float>(inner.left) + slide_.value() - scroll_.value();
  const float middle = static_cast<float>(box_.top + box_.bottom) / 2;
  const float half = line_.height / 2 + static_cast<float>(Scale(1, dpi_));
  if (text_.empty()) {
    painter.Text(kHint, inner, Style(), theme_.text_faint, TextAlign::kLeft);
  } else {
    if (const float strength = selected_.value(); strength > 0 && right_.value() > left_.value()) {
      painter.FillRoundF(origin + left_.value(), middle - half, origin + right_.value(),
                         middle + half, static_cast<float>(Scale(4, dpi_)),
                         Faded(theme_.selection, strength));
    }
    // What was already there stays; the rest of the address comes in with it.
    const size_t at = content_.resting.empty() ? std::wstring::npos : text_.find(content_.resting);
    if (shown_.value() < 1 && at != std::wstring::npos) {
      const float from = XOf(at);
      const float to = XOf(at + content_.resting.size());
      painter.DrawLine(line_, origin, middle, Faded(theme_.text, shown_.value()));
      painter.PushClip({static_cast<LONG>(origin + from), inner.top, static_cast<LONG>(origin + to),
                        inner.bottom});
      painter.DrawLine(line_, origin, middle, Faded(theme_.text, 1 - shown_.value()));
      painter.PopClip();
    } else {
      painter.DrawLine(line_, origin, middle, theme_.text);
    }
  }
  if (caret_on_ && HasFocus() && selection_start_ == selection_end_) {
    const float x = origin + caret_x_.value();
    const float width = static_cast<float>(dpi_) / 96 * 1.5f;
    painter.FillRoundF(x, middle - half, x + width, middle + half, width / 2, theme_.text);
  }
  painter.PopClip();
}

void AddressField::Select(size_t anchor, size_t caret) {
  SendMessageW(edit_, EM_SETSEL, static_cast<WPARAM>(anchor), static_cast<LPARAM>(caret));
}

void AddressField::SelectWord(size_t index) {
  if (text_.empty()) return;
  size_t first = std::min(index, text_.size() - 1);
  size_t last = first;
  const bool word = IsWordCharacter(text_[first]);
  while (first > 0 && IsWordCharacter(text_[first - 1]) == word) --first;
  while (last < text_.size() && IsWordCharacter(text_[last]) == word) ++last;
  Select(first, last);
}

void AddressField::DeleteWordBack() {
  size_t from = caret_;
  if (selection_start_ == selection_end_) {
    while (from > 0 && !IsWordCharacter(text_[from - 1])) --from;
    while (from > 0 && IsWordCharacter(text_[from - 1])) --from;
    Select(from, caret_);
  }
  SendMessageW(edit_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
}

void AddressField::OnMouseDown(POINT point) {
  Focus();
  const DWORD now = GetTickCount();
  if (double_click_time_ != 0 && now - double_click_time_ < GetDoubleClickTime()) {
    double_click_time_ = 0;
    Select(0, text_.size());
    return;
  }
  const size_t index = IndexAt(point);
  anchor_ = GetKeyState(VK_SHIFT) < 0
                ? (caret_ == selection_end_ ? selection_start_ : selection_end_)
                : index;
  selecting_ = true;
  Select(anchor_, index);
}

void AddressField::OnDoubleClick(POINT point) {
  Focus();
  double_click_time_ = GetTickCount();
  SelectWord(IndexAt(point));
}

void AddressField::OnMouseDrag(POINT point) {
  if (selecting_) Select(anchor_, IndexAt(point));
}

bool AddressField::CopyAll() const {
  if (selection_start_ != 0 || selection_end_ != text_.size() || text_ != content_.text ||
      content_.copied.empty()) {
    return false;
  }
  const size_t bytes = (content_.copied.size() + 1) * sizeof(wchar_t);
  const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (!memory) return false;
  if (void* target = GlobalLock(memory)) {
    std::memcpy(target, content_.copied.c_str(), bytes);
    GlobalUnlock(memory);
  }
  if (!OpenClipboard(edit_)) {
    GlobalFree(memory);
    return false;
  }
  EmptyClipboard();
  if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
  CloseClipboard();
  return true;
}

void AddressField::PlaceIme() const {
  const HIMC context = ImmGetContext(edit_);
  if (!context) return;
  POINT point{TextRect().left + static_cast<LONG>(XOf(caret_) - scroll_.target()),
              (box_.top + box_.bottom) / 2 - static_cast<LONG>(line_.height / 2)};
  MapWindowPoints(parent_, edit_, &point, 1);
  COMPOSITIONFORM form{};
  form.dwStyle = CFS_FORCE_POSITION;
  form.ptCurrentPos = point;
  ImmSetCompositionWindow(context, &form);
  ImmReleaseContext(edit_, context);
}

LRESULT CALLBACK AddressField::EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<AddressField*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->OnEditMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT AddressField::OnEditMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_KEYDOWN:
      if (wparam == VK_RETURN) {
        if (callbacks_.on_submit) callbacks_.on_submit(text_);
        return 0;
      }
      if ((wparam == VK_UP || wparam == VK_DOWN) && callbacks_.on_key &&
          callbacks_.on_key(static_cast<UINT>(wparam))) {
        return 0;
      }
      if (wparam == VK_ESCAPE) {
        if (callbacks_.on_cancel) callbacks_.on_cancel();
        return 0;
      }
      break;
    case WM_CHAR:
      if (wparam == VK_RETURN || wparam == VK_ESCAPE) return 0;  // no beep
      if (wparam == 0x7F) {                                      // Ctrl+Backspace
        DeleteWordBack();
        return 0;
      }
      break;
    case WM_COPY:
      if (CopyAll()) return 0;
      break;
    case WM_IME_STARTCOMPOSITION:
      PlaceIme();
      break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
      caret_on_ = true;
      blinks_left_ = kBlinks;
      // Decided later, when the new focus is settled.
      PostMessageW(edit_, kCheckFocus, 0, 0);
      if (callbacks_.on_changed) callbacks_.on_changed();
      break;
    case kCheckFocus:
      // The user clicked the page. Switching to another app keeps what was typed.
      if (visible_ && in_column_ && !HasFocus() && GetForegroundWindow() == parent_ &&
          callbacks_.on_cancel) {
        callbacks_.on_cancel();
      }
      return 0;
    default:
      break;
  }
  const LRESULT result = CallWindowProcW(edit_proc_, edit_, message, wparam, lparam);
  if (visible_ && ChangesContent(message)) Refresh();
  return result;
}

}  // namespace sill
