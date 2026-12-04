#include "ui/suggestion_window.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <utility>

#include "ui/back_buffer.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillSuggestions";
// DWMWA_WINDOW_CORNER_PREFERENCE and DWMWCP_ROUND, DWMWA_BORDER_COLOR.
constexpr DWORD kCornerPreference = 33;
constexpr DWORD kBorderColor = 34;
constexpr int kRoundCorners = 2;

}  // namespace

SuggestionWindow::~SuggestionWindow() {
  if (hwnd_) DestroyWindow(hwnd_);
}

bool SuggestionWindow::Create(HWND owner, HINSTANCE instance, Callbacks callbacks) {
  owner_ = owner;
  callbacks_ = std::move(callbacks);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, 0, 0, 0, 0,
                       owner, nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  return true;
}

void SuggestionWindow::Show(const RECT& box, UINT dpi, const Theme& theme) {
  if (!hwnd_) return;
  RECT place = box;
  MapWindowPoints(owner_, nullptr, reinterpret_cast<POINT*>(&place), 2);
  box_ = box;
  dpi_ = dpi;
  back_ = Color(theme.field);
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme.field_border, sizeof(theme.field_border));
  RECT now{};
  GetWindowRect(hwnd_, &now);
  if (visible_ && EqualRect(&now, &place)) {  // only drawn again, under what is over it
    InvalidateRect(hwnd_, nullptr, FALSE);
    return;
  }
  SetWindowPos(hwnd_, HWND_TOP, place.left, place.top, place.right - place.left,
               place.bottom - place.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  visible_ = true;
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void SuggestionWindow::Hide() {
  if (!visible_) return;
  visible_ = false;
  tracking_ = false;
  ShowWindow(hwnd_, SW_HIDE);
}

POINT SuggestionWindow::InOwner(LPARAM lparam) const {
  return {GET_X_LPARAM(lparam) + box_.left, GET_Y_LPARAM(lparam) + box_.top};
}

LRESULT SuggestionWindow::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      const HDC dc = BeginPaint(hwnd_, &ps);
      const RECT here{0, 0, box_.right - box_.left, box_.bottom - box_.top};
      const BackBuffer buffer(dc, here);
      if (buffer && painter_.Begin(buffer.dc(), box_, dpi_)) {
        painter_.Clear(back_);
        callbacks_.paint(painter_);
        painter_.End();
        GdiFlush();
        buffer.Present();
      }
      EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      callbacks_.moved(InOwner(lparam));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      callbacks_.moved({-1, -1});
      return 0;
    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN:
      callbacks_.clicked(InOwner(lparam), message == WM_MBUTTONDOWN);
      return 0;
    default:
      return DefWindowProcW(hwnd_, message, wparam, lparam);
  }
}

LRESULT CALLBACK SuggestionWindow::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self =
        static_cast<SuggestionWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<SuggestionWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
