#include "ui/menu.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "ui/back_buffer.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillMenu";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND

// Device-independent pixels.
constexpr int kPad = 5;
constexpr int kRow = 32;
constexpr int kLine = 9;
constexpr int kLead = 12;
constexpr int kMark = 24;  // for the checks, when there are any
constexpr int kKeysGap = 32;
constexpr int kMinWidth = 180;
constexpr int kMaxWidth = 420;

enum Timer : UINT_PTR { kFadeTimer = 1, kChildTimer };
constexpr UINT kFrameMs = 15;
constexpr int kFadeStep = 48;  // of 255, for each frame
constexpr UINT kChildMs = 200;
constexpr UINT kOwnerKey = WM_APP + 1;  // 0 for one that ends it

constexpr wchar_t kGlyphCheck[] = L"\uE73E";
constexpr wchar_t kGlyphMore[] = L"\uE76C";

}  // namespace

Menu::~Menu() {
  child_.reset();
  if (hwnd_) DestroyWindow(hwnd_);
}

bool Menu::CreateAs(HWND owner, HINSTANCE instance, Menu* parent) {
  owner_ = owner;
  instance_ = instance;
  parent_ = parent;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP,
                       0, 0, 0, 0, owner, nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  return true;
}

void Menu::Show(std::vector<MenuItem> items, POINT point, UINT dpi, const Theme& theme, bool motion,
                Done done) {
  Finish(std::nullopt);
  items = TidyMenu(std::move(items));
  if (!hwnd_ || items.empty()) {
    if (done) done(std::nullopt);
    return;
  }
  dpi_ = dpi;
  theme_ = theme;
  motion_ = motion;
  done_ = std::move(done);
  Open(std::move(items), {point.x, point.y, point.x, point.y}, false);
  WatchMouse(true);
}

void Menu::WatchMouse(bool on) const {
  constexpr USHORT kGeneric = 1;
  constexpr USHORT kMouse = 2;
  const RAWINPUTDEVICE mouse{
      kGeneric, kMouse, on ? static_cast<DWORD>(RIDEV_INPUTSINK) : static_cast<DWORD>(RIDEV_REMOVE),
      on ? hwnd_ : nullptr};
  RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
}

bool Menu::Contains(POINT point) const {
  RECT rect{};
  if (visible_ && GetWindowRect(hwnd_, &rect) && PtInRect(&rect, point)) return true;
  return child_ && child_->Contains(point);
}

void Menu::OnMouseElsewhere(HRAWINPUT input) {
  RAWINPUT raw{};
  UINT size = sizeof(raw);
  if (GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) ==
          static_cast<UINT>(-1) ||
      raw.header.dwType != RIM_TYPEMOUSE) {
    return;
  }
  constexpr USHORT kDown = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN |
                           RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_BUTTON_4_DOWN |
                           RI_MOUSE_BUTTON_5_DOWN;
  POINT point;
  if ((raw.data.mouse.usButtonFlags & kDown) == 0 || !GetCursorPos(&point) || Contains(point))
    return;
  Finish(std::nullopt, false);
}

bool Menu::OnOwnerKey(UINT key) {
  if (!visible_) return false;
  switch (key) {
    case VK_SHIFT:
    case VK_CONTROL:
    case VK_MENU:
      return false;
    case VK_UP:
    case VK_DOWN:
    case VK_LEFT:
    case VK_RIGHT:
      // A page does not tell of Enter: once the arrows are used, the keys are for the menu only.
    case VK_ESCAPE:
    case VK_RETURN:
    case VK_SPACE:
      // Later: this may be inside a call of the engine.
      PostMessageW(hwnd_, kOwnerKey, key, 0);
      return true;
    default:
      PostMessageW(hwnd_, kOwnerKey, 0, 0);
      return false;
  }
}

void Menu::OnOwnerInactive(HWND next) {
  if (visible_ && next != hwnd_) Finish(std::nullopt, false);
}

void Menu::Open(std::vector<MenuItem> items, const RECT& beside, bool is_child) {
  items_ = std::move(items);
  hover_ = kNone;
  pressed_ = false;
  width_ = Width();
  const int height = Height();
  const POINT near_point{beside.left, beside.top};
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromPoint(near_point, MONITOR_DEFAULTTONEAREST), &monitor);
  const RECT& work = monitor.rcWork;
  int left = static_cast<int>(beside.right);
  int top = static_cast<int>(beside.top) - (is_child ? S(kPad) : 0);
  if (left + width_ > work.right) left = static_cast<int>(beside.left) - width_;
  if (top + height > work.bottom) {
    top = is_child ? static_cast<int>(work.bottom) - height : static_cast<int>(beside.top) - height;
  }
  left = std::max(left, static_cast<int>(work.left));
  top = std::max(top, static_cast<int>(work.top));
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  alpha_ = motion_ ? 0 : 255;
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
  if (alpha_ < 255) SetTimer(hwnd_, kFadeTimer, kFrameMs, nullptr);
  visible_ = true;
  SetWindowPos(hwnd_, HWND_TOP, left, top, width_, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Menu::Close() {
  if (child_) child_->Close();
  child_row_ = kNone;
  if (!visible_) return;
  visible_ = false;
  tracking_ = false;
  if (!parent_) WatchMouse(false);
  KillTimer(hwnd_, kFadeTimer);
  KillTimer(hwnd_, kChildTimer);
  ShowWindow(hwnd_, SW_HIDE);
  items_.clear();
}

void Menu::Finish(std::optional<int> chosen, bool focus_owner) {
  Menu& root = Root();
  if (&root != this) {
    root.Finish(chosen, focus_owner);
    return;
  }
  if (!visible_) return;
  // Otherwise Windows may give the focus to another program.
  const bool active = focus_owner && GetActiveWindow() == hwnd_;
  const Done done = std::exchange(done_, nullptr);
  if (active) {
    visible_ = false;  // losing the focus would end it again
    SetActiveWindow(owner_);
    visible_ = true;
  }
  Close();
  if (done) done(chosen);
}

bool Menu::IsChoice(size_t index) const {
  return index < items_.size() && items_[index].id != 0 && items_[index].enabled;
}

int Menu::RowHeight(size_t index) const { return S(items_[index].id == 0 ? kLine : kRow); }

int Menu::Width() const {
  float widest = 0;
  bool marks = false;
  for (const MenuItem& item : items_) {
    float width = painter_.Line(item.text, TextStyle::kBody, dpi_).width;
    if (!item.keys.empty()) {
      width +=
          painter_.Line(item.keys, TextStyle::kSmall, dpi_).width + static_cast<float>(S(kKeysGap));
    }
    if (!item.children.empty()) width += static_cast<float>(S(kMark));
    widest = std::max(widest, width);
    marks |= item.checked;
  }
  const int wanted =
      static_cast<int>(std::ceil(widest)) + 2 * S(kPad + kLead) + (marks ? S(kMark) : 0) + 1;
  return std::clamp(wanted, S(kMinWidth), S(kMaxWidth));
}

int Menu::Height() const {
  int height = 2 * S(kPad);
  for (size_t i = 0; i < items_.size(); ++i) height += RowHeight(i);
  return height;
}

RECT Menu::RowRect(size_t index) const {
  int top = S(kPad);
  for (size_t i = 0; i < index; ++i) top += RowHeight(i);
  return {S(kPad), top, width_ - S(kPad), top + RowHeight(index)};
}

size_t Menu::RowAt(POINT point) const {
  for (size_t i = 0; i < items_.size(); ++i) {
    const RECT row = RowRect(i);
    if (PtInRect(&row, point)) return i;
  }
  return kNone;
}

void Menu::SetHover(size_t index) {
  if (index != kNone && !IsChoice(index)) index = kNone;
  if (hover_ == index) return;
  hover_ = index;
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Menu::OpenChild(size_t index, bool by_key) {
  if (!IsChoice(index) || items_[index].children.empty()) return;
  if (child_row_ == index && child_ && child_->visible_) {
    if (by_key && child_->hover_ == kNone) child_->Step(1);
    return;
  }
  if (!child_) {
    child_ = std::make_unique<Menu>(painter_);
    if (!child_->CreateAs(hwnd_, instance_, this)) {
      child_.reset();
      return;
    }
  }
  child_->Close();
  child_->dpi_ = dpi_;
  child_->theme_ = theme_;
  child_->motion_ = motion_;
  RECT row = RowRect(index);
  MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&row), 2);
  child_row_ = index;
  child_->Open(items_[index].children, row, true);
  if (by_key) child_->Step(1);
}

void Menu::Choose(size_t index) {
  if (!IsChoice(index)) return;
  if (!items_[index].children.empty()) {
    OpenChild(index, false);
    return;
  }
  Finish(items_[index].id);
}

void Menu::Step(int step) {
  const int count = static_cast<int>(items_.size());
  int at = hover_ == kNone ? (step > 0 ? -1 : 0) : static_cast<int>(hover_);
  for (int i = 0; i < count; ++i) {
    at = (at + step + count) % count;
    if (IsChoice(static_cast<size_t>(at))) {
      SetHover(static_cast<size_t>(at));
      if (child_ && child_row_ != hover_) {
        child_->Close();
        child_row_ = kNone;
      }
      return;
    }
  }
}

bool Menu::OnKey(UINT key) {
  // The keys come to the first one, and are for the last one that is open.
  if (child_ && child_->visible_ && child_->hover_ != kNone) {
    if (key == VK_LEFT && !(child_->child_ && child_->child_->visible_)) {
      child_->Close();
      child_row_ = kNone;
      return true;
    }
    if (key != VK_ESCAPE && child_->OnKey(key)) return true;
  }
  switch (key) {
    case VK_ESCAPE:
      Finish(std::nullopt);
      return true;
    case VK_DOWN:
      Step(1);
      return true;
    case VK_UP:
      Step(-1);
      return true;
    case VK_RETURN:
    case VK_SPACE:
      if (hover_ != kNone && !items_[hover_].children.empty()) {
        OpenChild(hover_, true);
      } else {
        Choose(hover_);
      }
      return true;
    case VK_RIGHT:
      OpenChild(hover_, true);
      return true;
    default:
      return false;
  }
}

void Menu::OnTimer(UINT_PTR timer) {
  if (timer == kFadeTimer) {
    alpha_ = std::min(alpha_ + kFadeStep, 255);
    SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
    if (alpha_ == 255) KillTimer(hwnd_, kFadeTimer);
  } else if (timer == kChildTimer) {
    KillTimer(hwnd_, kChildTimer);
    if (hover_ == kNone || hover_ == child_row_) return;
    if (child_) child_->Close();
    child_row_ = kNone;
    OpenChild(hover_, false);
  }
}

void Menu::PaintRow(size_t index) {
  const MenuItem& item = items_[index];
  const RECT row = RowRect(index);
  if (item.id == 0) {
    const LONG middle = (row.top + row.bottom) / 2;
    painter_.Fill({row.left + S(4), middle, row.right - S(4), middle + 1}, theme_.divider);
    return;
  }
  const bool lit = item.enabled && (hover_ == index || child_row_ == index);
  if (lit) {
    painter_.FillRound(row, static_cast<float>(S(metrics::kButtonRadius)), theme_.hover);
  }
  const bool marks = std::ranges::any_of(items_, &MenuItem::checked);
  int left = static_cast<int>(row.left) + S(kLead);
  if (marks) {
    if (item.checked) {
      painter_.Text(kGlyphCheck, {left - S(4), row.top, left + S(kMark) - S(8), row.bottom},
                    TextStyle::kIcon, theme_.text, TextAlign::kCenter);
    }
    left += S(kMark);
  }
  int right = static_cast<int>(row.right) - S(kLead);
  if (!item.children.empty()) {
    painter_.Text(kGlyphMore, {right - S(12), row.top, right + S(4), row.bottom}, TextStyle::kIcon,
                  item.enabled ? theme_.text_muted : theme_.text_faint, TextAlign::kCenter);
    right -= S(kMark);
  }
  if (!item.keys.empty()) {
    const int width =
        static_cast<int>(std::ceil(painter_.Line(item.keys, TextStyle::kSmall, dpi_).width)) + 1;
    painter_.Text(item.keys, {right - width, row.top, right, row.bottom}, TextStyle::kSmall,
                  item.enabled ? theme_.text_muted : theme_.text_faint, TextAlign::kLeft);
    right -= width + S(8);
  }
  painter_.Text(item.text, {left, row.top, right, row.bottom}, TextStyle::kBody,
                item.enabled ? theme_.text : theme_.text_faint, TextAlign::kLeft);
}

void Menu::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      painter_.Clear(Color(theme_.field));
      for (size_t i = 0; i < items_.size(); ++i) PaintRow(i);
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT Menu::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  switch (message) {
    case WM_PAINT:
      Paint();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_TIMER:
      OnTimer(wparam);
      return 0;
    case WM_ACTIVATE:
      if (LOWORD(wparam) == WA_INACTIVE && !parent_ && visible_) Finish(std::nullopt, false);
      return 0;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_INPUT:
      if (!parent_) OnMouseElsewhere(reinterpret_cast<HRAWINPUT>(lparam));
      break;
    case kOwnerKey:
      if (!visible_) return 0;
      if (wparam == 0) {
        Finish(std::nullopt);
        return 0;
      }
      if (wparam >= VK_LEFT && wparam <= VK_DOWN && GetFocus() != hwnd_) {
        SetActiveWindow(hwnd_);
        SetFocus(hwnd_);
      }
      OnKey(static_cast<UINT>(wparam));
      return 0;
    case WM_KEYDOWN:
      if (OnKey(static_cast<UINT>(wparam))) return 0;
      break;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      if (const size_t before = hover_; true) {
        SetHover(RowAt(point));
        if (hover_ != before && hover_ != kNone) SetTimer(hwnd_, kChildTimer, kChildMs, nullptr);
      }
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      KillTimer(hwnd_, kChildTimer);
      SetHover(kNone);
      return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
      pressed_ = true;
      return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
      if (std::exchange(pressed_, false)) Choose(RowAt(point));
      return 0;
    case WM_CLOSE:  // Alt+F4 is about the program
      if (!parent_) {
        Finish(std::nullopt);
        PostMessageW(owner_, WM_CLOSE, 0, 0);
      }
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK Menu::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<Menu*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<Menu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && message == WM_NCDESTROY) {  // with the window that owns it
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    self->visible_ = false;
    self->hwnd_ = nullptr;
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return self ? self->OnMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
