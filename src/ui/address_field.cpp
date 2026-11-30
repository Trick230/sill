#include "ui/address_field.h"

#include <commctrl.h>

#include <algorithm>
#include <utility>

namespace sill {
namespace {

constexpr wchar_t kClassName[] = L"SillAddressField";
constexpr int kEditId = 1;
constexpr int kFontSize = 16;
constexpr int kFrameRadius = 12;
constexpr int kMaxInput = 32'768;

}  // namespace

AddressField::~AddressField() {
  if (frame_) DestroyWindow(frame_);
  if (font_) DeleteObject(font_);
  if (surface_brush_) DeleteObject(surface_brush_);
}

bool AddressField::Create(HWND parent, HINSTANCE instance, Painter& painter, Callbacks callbacks) {
  painter_ = &painter;
  callbacks_ = std::move(callbacks);
  WNDCLASSW wc{};
  wc.lpfnWndProc = FrameProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
  wc.lpszClassName = kClassName;
  RegisterClassW(&wc);
  frame_ = CreateWindowExW(0, kClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0,
                           0, 0, 0, parent, nullptr, instance, nullptr);
  if (!frame_) return false;
  SetWindowLongPtrW(frame_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  edit_ = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0,
                          frame_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditId)), instance,
                          nullptr);
  if (!edit_) return false;
  SendMessageW(edit_, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"Search or type an address"));
  SendMessageW(edit_, EM_SETLIMITTEXT, kMaxInput, 0);
  SetWindowLongPtrW(edit_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  edit_proc_ = reinterpret_cast<WNDPROC>(
      SetWindowLongPtrW(edit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditProc)));
  return true;
}

void AddressField::SetTheme(const Theme& theme) {
  theme_ = theme;
  if (surface_brush_) DeleteObject(surface_brush_);
  surface_brush_ = CreateSolidBrush(theme.surface);
  InvalidateRect(frame_, nullptr, TRUE);
  InvalidateRect(edit_, nullptr, TRUE);
}

void AddressField::Show(const RECT& page, UINT dpi, bool over_page, const std::wstring& text) {
  over_page_ = over_page;
  visible_ = true;
  Layout(page, dpi);
  SetWindowTextW(edit_, text.c_str());
  SetWindowPos(frame_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  Focus();
}

void AddressField::Layout(const RECT& page, UINT dpi) {
  if (!visible_) return;
  if (dpi != dpi_) {
    dpi_ = dpi;
    const HFONT old = font_;
    font_ = CreateFontW(-Scale(kFontSize, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH, L"Segoe UI Variable Text");
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (old) DeleteObject(old);
  }
  const int page_width = static_cast<int>(page.right - page.left);
  const int page_height = static_cast<int>(page.bottom - page.top);
  const int height = Scale(metrics::kFieldHeight, dpi);
  const int width =
      std::max(0, std::min(Scale(metrics::kFieldMaxWidth, dpi), page_width - Scale(48, dpi)));
  const int x = static_cast<int>(page.left) + (page_width - width) / 2;
  const int y = static_cast<int>(page.top) +
                (over_page_ ? Scale(20, dpi) : std::max(0, (page_height - height) * 2 / 5));
  SetWindowPos(frame_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
  // Over a page the corners must not show the column colour.
  const int diameter = Scale(kFrameRadius, dpi) * 2;
  SetWindowRgn(
      frame_,
      over_page_ ? CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter) : nullptr,
      TRUE);
  const int edit_height = Scale(kFontSize + 8, dpi);
  SetWindowPos(edit_, nullptr, Scale(18, dpi), (height - edit_height) / 2,
               std::max(0, width - Scale(36, dpi)), edit_height, SWP_NOZORDER | SWP_NOACTIVATE);
  InvalidateRect(frame_, nullptr, TRUE);
}

void AddressField::Hide() {
  if (!visible_) return;
  visible_ = false;
  ShowWindow(frame_, SW_HIDE);
}

void AddressField::Focus() {
  SetFocus(edit_);
  SendMessageW(edit_, EM_SETSEL, 0, -1);
}

void AddressField::Submit() {
  const int length = GetWindowTextLengthW(edit_);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  text.resize(static_cast<size_t>(GetWindowTextW(edit_, text.data(), length + 1)));
  if (callbacks_.on_submit) callbacks_.on_submit(std::move(text));
}

void AddressField::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(frame_, &ps);
  RECT rect;
  GetClientRect(frame_, &rect);
  if (painter_->Begin(dc, rect, dpi_)) {
    const float radius = static_cast<float>(Scale(kFrameRadius, dpi_));
    painter_->Fill(rect, over_page_ ? theme_.surface : theme_.background);
    painter_->FillRound(rect, radius, theme_.surface);
    painter_->StrokeRound(rect, radius, theme_.border);
    painter_->End();
  }
  EndPaint(frame_, &ps);
}

LRESULT CALLBACK AddressField::FrameProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<AddressField*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self) {
    switch (message) {
      case WM_PAINT:
        self->Paint();
        return 0;
      case WM_ERASEBKGND:
        return 1;
      case WM_DESTROY:  // the parent window went first
        self->frame_ = nullptr;
        break;
      case WM_LBUTTONDOWN:
        SetFocus(self->edit_);
        return 0;
      case WM_CTLCOLOREDIT: {
        const auto dc = reinterpret_cast<HDC>(wparam);
        SetTextColor(dc, self->theme_.text);
        SetBkColor(dc, self->theme_.surface);
        return reinterpret_cast<LRESULT>(self->surface_brush_);
      }
      default:
        break;
    }
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT CALLBACK AddressField::EditProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<AddressField*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->OnEditMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT AddressField::OnEditMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_KEYDOWN && wparam == VK_RETURN) {
    Submit();
    return 0;
  }
  if (message == WM_KEYDOWN && wparam == VK_ESCAPE) {
    if (callbacks_.on_cancel) callbacks_.on_cancel();
    return 0;
  }
  if (message == WM_CHAR && (wparam == VK_RETURN || wparam == VK_ESCAPE)) return 0;  // no beep
  return CallWindowProcW(edit_proc_, edit_, message, wparam, lparam);
}

}  // namespace sill
