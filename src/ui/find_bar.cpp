#include "ui/find_bar.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "ui/back_buffer.h"
#include "ui/frame_clock.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillFindBar";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND
constexpr size_t kMaxText = 500;

// Device-independent pixels.
constexpr int kWidth = 340;
constexpr int kHeight = 44;
constexpr int kLead = 14;
constexpr int kButton = 30;
constexpr int kInset = 7;
constexpr int kCount = 74;
constexpr int kTravel = 10;

constexpr UINT_PTR kMotionTimer = 1;
constexpr float kMotionSeconds = 0.16f;

constexpr wchar_t kGlyphUp[] = L"\uE70E";
constexpr wchar_t kGlyphDown[] = L"\uE70D";
constexpr wchar_t kGlyphClose[] = L"\uE711";

LONGLONG Ticks() {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return now.QuadPart;
}

}  // namespace

FindBar::~FindBar() {
  accessible_.reset();
  if (hwnd_) DestroyWindow(hwnd_);
}

bool FindBar::Create(HWND owner, HINSTANCE instance, Callbacks callbacks) {
  owner_ = owner;
  callbacks_ = std::move(callbacks);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, kClass, L"", WS_POPUP, 0, 0, 0, 0, owner,
                       nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  accessible_ = std::make_unique<Accessible>(
      hwnd_, 0,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke =
                             [this](const AccessibleItem& item) {
                               if (visible_) Click(static_cast<Part>(item.which));
                             },
                         .focus = [this]() -> std::optional<AccessibleItem> {
                           if (!visible_ || !HasFocus()) return std::nullopt;
                           return AccessibleItem{.which = 0};
                         }});
  return true;
}

// The field, read with what was found, and the buttons.
std::vector<AccessibleItem> FindBar::AccessibleItems() const {
  std::vector<AccessibleItem> out;
  if (!visible_) return out;
  RECT field{};
  GetClientRect(hwnd_, &field);
  field.right = ButtonRect(Part::kPrevious).left;
  std::wstring found = text_.empty() ? std::wstring()
                       : count_ == 0 ? L"No matches"
                                     : std::to_wstring(index_) + L" of " + std::to_wstring(count_);
  out.push_back({.kind = 0,
                 .which = static_cast<int>(Part::kNone),
                 .role = AccessibleRole::kText,
                 .name = L"Find on page",
                 .help = text_.empty() ? found : text_ + L", " + found,
                 .rect = field});
  constexpr std::pair<Part, const wchar_t*> kButtons[] = {
      {Part::kPrevious, L"Previous match"}, {Part::kNext, L"Next match"}, {Part::kClose, L"Close"}};
  for (const auto& [part, name] : kButtons) {
    out.push_back({.kind = 0,
                   .which = static_cast<int>(part),
                   .role = AccessibleRole::kButton,
                   .name = name,
                   .rect = ButtonRect(part),
                   .enabled = part == Part::kClose || count_ > 0});
  }
  return out;
}

void FindBar::Show(POINT corner, UINT dpi, const Theme& theme, bool motion) {
  if (!hwnd_) return;
  theme_ = theme;
  selected_ = !text_.empty();
  hover_ = pressed_ = Part::kNone;
  if (!visible_) index_ = count_ = 0;
  visible_ = true;
  motion_ = motion;
  if (!motion) shown_ = 1;
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  MoveTo(corner, dpi);
  if (shown_ < 1) {
    last_frame_ = Ticks();
    FrameClock::Start(hwnd_, kMotionTimer);
  }
  ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  SetActiveWindow(hwnd_);
  SetFocus(hwnd_);
}

void FindBar::MoveTo(POINT corner, UINT dpi) {
  if (!visible_) return;
  dpi_ = dpi;
  corner_ = corner;
  Arrange();
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void FindBar::Arrange() {
  // Comes down from a little above as it appears.
  const float left = 1 - shown_;
  const float eased = 1 - left * left * left;
  const int width = S(kWidth);
  const int above = static_cast<int>(std::lround(static_cast<float>(S(kTravel)) * (1 - eased)));
  SetWindowPos(hwnd_, nullptr, static_cast<int>(corner_.x) - width,
               static_cast<int>(corner_.y) - above, width, S(kHeight),
               SWP_NOACTIVATE | SWP_NOZORDER);
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(std::lround(eased * 255)), LWA_ALPHA);
}

void FindBar::OnFrame() {
  LARGE_INTEGER frequency;
  QueryPerformanceFrequency(&frequency);
  const LONGLONG now = Ticks();
  const float step = static_cast<float>(now - last_frame_) /
                     static_cast<float>(frequency.QuadPart) / kMotionSeconds;
  last_frame_ = now;
  shown_ = std::clamp(shown_ + (visible_ ? step : -step), 0.0f, 1.0f);
  Arrange();
  if (shown_ > 0 && shown_ < 1) return;
  FrameClock::Stop(hwnd_, kMotionTimer);
  if (!visible_) ShowWindow(hwnd_, SW_HIDE);
}

void FindBar::Hide() {
  if (!visible_) return;
  visible_ = false;
  // Otherwise Windows may give the focus to another program.
  if (GetActiveWindow() == hwnd_) SetActiveWindow(owner_);
  tracking_ = false;
  if (motion_) {
    last_frame_ = Ticks();
    FrameClock::Start(hwnd_, kMotionTimer);
  } else {
    shown_ = 0;
    ShowWindow(hwnd_, SW_HIDE);
  }
}

void FindBar::SetFound(int index, int count) {
  if (index_ == index && count_ == count) return;
  index_ = index;
  count_ = count;
  if (accessible_) accessible_->Changed();
  if (accessible_ && visible_ && !text_.empty()) {
    accessible_->Announce(count == 0 ? std::wstring(L"No matches")
                                     : std::to_wstring(index) + L" of " + std::to_wstring(count),
                          false);
  }
  if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FindBar::SetQuery(std::wstring text) {
  text_ = std::move(text);
  selected_ = !text_.empty();
  index_ = count_ = 0;
  if (visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FindBar::SetText(std::wstring text) {
  if (text.size() > kMaxText) text.resize(kMaxText);
  selected_ = false;
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (text == text_) return;
  text_ = std::move(text);
  if (accessible_) accessible_->Changed();
  if (text_.empty()) SetFound(0, 0);
  callbacks_.on_text(text_);
}

void FindBar::OnChar(wchar_t c) {
  if (c < 0x20 || c == 0x7F) return;
  SetText((selected_ ? std::wstring() : text_) + c);
}

void FindBar::Copy() const {
  const size_t bytes = (text_.size() + 1) * sizeof(wchar_t);
  if (text_.empty() || !OpenClipboard(hwnd_)) return;
  if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    void* target = GlobalLock(memory);
    if (target) {
      std::memcpy(target, text_.c_str(), bytes);
      GlobalUnlock(memory);
    }
    EmptyClipboard();
    if (!target || !SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
  }
  CloseClipboard();
}

void FindBar::Paste() {
  if (!OpenClipboard(hwnd_)) return;
  std::wstring pasted;
  if (const HANDLE memory = GetClipboardData(CF_UNICODETEXT)) {
    if (const auto* text = static_cast<const wchar_t*>(GlobalLock(memory))) {
      pasted.assign(text, wcsnlen(text, std::min(GlobalSize(memory) / sizeof(wchar_t), kMaxText)));
      GlobalUnlock(memory);
    }
  }
  CloseClipboard();
  pasted = pasted.substr(0, pasted.find_first_of(L"\r\n"));
  if (!pasted.empty()) SetText((selected_ ? std::wstring() : text_) + pasted);
}

bool FindBar::OnKey(UINT key) {
  const bool control = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0;
  switch (key) {
    case VK_ESCAPE:
      callbacks_.on_close();
      return true;
    case VK_RETURN:
      if (!text_.empty()) callbacks_.on_step(GetKeyState(VK_SHIFT) >= 0);
      return true;
    case VK_DOWN:
    case VK_UP:
      if (!text_.empty()) callbacks_.on_step(key == VK_DOWN);
      return true;
    case VK_BACK: {
      std::wstring rest = selected_ || control ? std::wstring() : text_;
      if (!rest.empty()) {
        // Both halves of a letter that takes two.
        const bool pair = rest.size() > 1 && IS_LOW_SURROGATE(rest.back());
        rest.resize(rest.size() - (pair ? 2 : 1));
      }
      SetText(std::move(rest));
      return true;
    }
    case VK_DELETE:
      if (selected_) SetText({});
      return true;
    case VK_LEFT:
    case VK_RIGHT:
    case VK_END:
      selected_ = false;
      InvalidateRect(hwnd_, nullptr, FALSE);
      return true;
    default:
      break;
  }
  if (!control) return false;
  if (key == 'A') {
    selected_ = !text_.empty();
    InvalidateRect(hwnd_, nullptr, FALSE);
  } else if (key == 'C') {
    Copy();
  } else if (key == 'X') {
    Copy();
    SetText({});
  } else if (key == 'V') {
    Paste();
  } else {
    return false;
  }
  return true;
}

RECT FindBar::ButtonRect(Part part) const {
  const int from_right = part == Part::kClose ? 0 : part == Part::kNext ? 1 : 2;
  const int right = S(kWidth) - S(kInset) - from_right * S(kButton);
  return {right - S(kButton), S(kInset), right, S(kHeight) - S(kInset)};
}

FindBar::Part FindBar::HitTest(POINT point) const {
  for (const Part part : {Part::kPrevious, Part::kNext, Part::kClose}) {
    const RECT rect = ButtonRect(part);
    if (PtInRect(&rect, point)) return part;
  }
  return Part::kNone;
}

void FindBar::SetHover(Part part) {
  if (hover_ == part) return;
  hover_ = part;
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void FindBar::Click(Part part) {
  if (part == Part::kClose) {
    callbacks_.on_close();
  } else if (part != Part::kNone && !text_.empty()) {
    callbacks_.on_step(part == Part::kNext);
  }
}

void FindBar::PaintButton(Part part, const wchar_t* glyph) {
  const RECT rect = ButtonRect(part);
  const bool works = part == Part::kClose || count_ > 0;
  if (hover_ == part && works) {
    painter_.FillRound(rect, static_cast<float>(S(metrics::kButtonRadius)), theme_.selected);
  }
  painter_.Text(glyph, rect, TextStyle::kIcon,
                !works           ? theme_.text_faint
                : hover_ == part ? theme_.text
                                 : theme_.text_muted,
                TextAlign::kCenter);
}

void FindBar::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      painter_.Clear(Color(theme_.field));
      const int buttons = static_cast<int>(ButtonRect(Part::kPrevious).left);
      const bool counted = !text_.empty();
      const int end = buttons - (counted ? S(kCount) : S(8));
      const RECT field{S(kLead), 0, end, area.bottom};
      const auto middle = static_cast<float>(area.bottom) / 2;
      if (text_.empty()) {
        painter_.Text(L"Find in the page", field, TextStyle::kBody, theme_.text_faint,
                      TextAlign::kLeft);
      }
      const TextLine line = painter_.Line(text_, TextStyle::kBody, dpi_);
      const auto room = static_cast<float>(field.right - field.left - S(2));
      // The end is what is being typed.
      const float x = static_cast<float>(field.left) - std::max(line.width - room, 0.0f);
      painter_.PushClip(field);
      const auto half = static_cast<float>(S(10));
      if (selected_) {
        painter_.FillRoundF(x, middle - half, x + line.width, middle + half,
                            static_cast<float>(S(3)), theme_.selection);
      }
      if (!text_.empty()) painter_.DrawLine(line, x, middle, theme_.text);
      if (!selected_ && GetFocus() == hwnd_) {
        const float caret = text_.empty() ? static_cast<float>(field.left) : x + line.width;
        const auto thick = static_cast<float>(std::max(S(1), 1));
        painter_.FillRoundF(caret, middle - half * 0.8f, caret + thick, middle + half * 0.8f, 0,
                            theme_.text);
      }
      painter_.PopClip();
      if (counted) {
        const std::wstring found =
            count_ == 0 ? std::wstring(L"None")
                        : std::to_wstring(index_) + L" of " + std::to_wstring(count_);
        painter_.Text(found, {end, 0, buttons, area.bottom}, TextStyle::kSmall, theme_.text_muted,
                      TextAlign::kCenter);
      }
      PaintButton(Part::kPrevious, kGlyphUp);
      PaintButton(Part::kNext, kGlyphDown);
      PaintButton(Part::kClose, kGlyphClose);
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT FindBar::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  if (LRESULT result = 0; accessible_ && accessible_->OnMessage(message, wparam, lparam, &result)) {
    return result;
  }
  const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  switch (message) {
    case WM_PAINT:
      Paint();
      return 0;
    case WM_TIMER:
      OnFrame();
      return 0;
    case WM_MOUSEACTIVATE:
      if (!visible_) return MA_NOACTIVATEANDEAT;  // on its way out
      break;
    case WM_ERASEBKGND:
      return 1;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
      InvalidateRect(hwnd_, nullptr, FALSE);
      return 0;
    case WM_KEYDOWN:
      if (OnKey(static_cast<UINT>(wparam))) return 0;
      break;
    case WM_CHAR:
      OnChar(static_cast<wchar_t>(wparam));
      return 0;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      SetHover(HitTest(point));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      SetHover(Part::kNone);
      return 0;
    case WM_LBUTTONDOWN:
      SetFocus(hwnd_);
      pressed_ = HitTest(point);
      return 0;
    case WM_LBUTTONUP:
      if (const Part part = std::exchange(pressed_, Part::kNone); part == HitTest(point)) {
        Click(part);
      }
      return 0;
    case WM_CLOSE:  // Alt+F4 is about the program
      PostMessageW(owner_, WM_CLOSE, 0, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK FindBar::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<FindBar*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<FindBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && message == WM_NCDESTROY) {  // with the window that owns it
    self->accessible_.reset();
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    self->visible_ = false;
    self->hwnd_ = nullptr;
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return self ? self->OnMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
