#include "ui/tip.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "ui/back_buffer.h"
#include "ui/motion_allowed.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillTip";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kSmallCorners = 3;         // DWMWCP_ROUNDSMALL

// Device-independent pixels.
constexpr int kHeight = 28;
constexpr int kLead = 10;

constexpr UINT_PTR kLeaveTimer = 1;
constexpr UINT_PTR kFadeTimer = 2;
constexpr UINT kFrameMs = 15;
constexpr int kFadeStep = 40;  // of 255, for each frame

}  // namespace

Tip::~Tip() {
  if (hwnd_) DestroyWindow(hwnd_);
}

bool Tip::Create(HWND owner, HINSTANCE instance, std::function<void()> clicked) {
  clicked_ = std::move(clicked);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  // The pointer goes through it to the page.
  const DWORD through = clicked_ ? 0 : static_cast<DWORD>(WS_EX_TRANSPARENT);
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE | through, kClass, L"",
                       WS_POPUP, 0, 0, 0, 0, owner, nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kSmallCorners, sizeof(kSmallCorners));
  SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
  return true;
}

void Tip::Show(std::wstring text, POINT corner, bool at_top, int max_width, UINT dpi,
               const Theme& theme, UINT milliseconds) {
  if (!hwnd_) return;
  text_ = std::move(text);
  dpi_ = dpi;
  theme_ = theme;
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  const float wide = painter_.Line(text_, TextStyle::kSmall, dpi_).width;
  const int width = std::min(static_cast<int>(std::ceil(wide)) + 1 + 2 * Scale(kLead, dpi_),
                             std::max(max_width, 1));
  const int height = Scale(kHeight, dpi_);
  if (!visible_) {
    alpha_ = MotionAllowed() ? 0 : 255;
    SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
    if (alpha_ < 255) SetTimer(hwnd_, kFadeTimer, kFrameMs, nullptr);
  }
  SetWindowPos(hwnd_, HWND_TOP, static_cast<int>(corner.x) - (at_top ? width : 0),
               static_cast<int>(corner.y) - (at_top ? 0 : height), width, height,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  visible_ = true;
  if (milliseconds > 0) {
    SetTimer(hwnd_, kLeaveTimer, milliseconds, nullptr);
  } else {
    KillTimer(hwnd_, kLeaveTimer);
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Tip::Hide() {
  if (!visible_) return;
  visible_ = false;
  KillTimer(hwnd_, kLeaveTimer);
  KillTimer(hwnd_, kFadeTimer);
  ShowWindow(hwnd_, SW_HIDE);
}

void Tip::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      const Color main = lit_ ? Faded(theme_.text, 0.85f) : theme_.text;
      painter_.Clear(Color(theme_.field));
      if (clicked_) painter_.Fill(area, main);
      const int lead = Scale(kLead, dpi_);
      painter_.Text(text_, {lead, 0, area.right - lead, area.bottom}, TextStyle::kSmall,
                    clicked_ ? Color(theme_.solid) : theme_.text_muted, TextAlign::kLeft);
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT CALLBACK Tip::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<Tip*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<Tip*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!self) return DefWindowProcW(hwnd, message, wparam, lparam);
  switch (message) {
    case WM_PAINT:
      self->Paint();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_TIMER:
      if (wparam == kFadeTimer) {
        self->alpha_ = std::min(self->alpha_ + kFadeStep, 255);
        SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(self->alpha_), LWA_ALPHA);
        if (self->alpha_ == 255) KillTimer(hwnd, kFadeTimer);
      } else {
        self->Hide();
      }
      return 0;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE: {
      const bool lit = message == WM_MOUSEMOVE;
      if (lit == self->lit_) return 0;
      self->lit_ = lit;
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
      if (lit) TrackMouseEvent(&track);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONUP:
      if (self->clicked_) self->clicked_();
      return 0;
    case WM_NCDESTROY:  // with the window that owns it
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      self->visible_ = false;
      self->hwnd_ = nullptr;
      break;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
