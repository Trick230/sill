#include "ui/extension_popup.h"

#include <dwmapi.h>

#include <algorithm>
#include <string_view>
#include <utility>

#include "core/json_text.h"
#include "core/url_input.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillExtension";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND

// As other browsers have it, in pixels of the page.
constexpr int kMinSide = 25;
constexpr int kMaxWidth = 800;
constexpr int kMaxHeight = 600;
constexpr int kStartWidth = 300;
constexpr int kStartHeight = 120;

constexpr UINT_PTR kMeasureTimer = 1;
constexpr UINT kMeasureMs = 120;
constexpr int kMeasures = 80;  // about ten seconds: some ask for their content first

constexpr UINT kClose = WM_APP + 1;

// Each view is a window of its own to the engine, so the popup would find itself when it asks for
// the tab in front. That is the one of the others that was seen last.
constexpr wchar_t kShim[] =
    LR"js((() => {
  const tabs = globalThis.chrome?.tabs;
  if (!tabs?.query) return;
  const query = tabs.query.bind(tabs);
  tabs.query = (what, then) => {
    const asksFront = what && what.active && (what.currentWindow || what.lastFocusedWindow ||
        what.windowId !== undefined);
    const answer = !asksFront ? query(what) : (async () => {
      const own = location.href;
      const { currentWindow, lastFocusedWindow, windowId, active, ...rest } = what;
      const all = (await query(rest)).filter((tab) => tab.url !== own && tab.windowType !== 'app');
      const self = await tabs.getCurrent?.().catch(() => undefined);
      return all.filter((tab) => tab.id !== self?.id)
          .sort((a, b) => (b.lastAccessed || 0) - (a.lastAccessed || 0)).slice(0, 1);
    })();
    if (typeof then !== 'function') return answer;
    answer.then(then);
  };
})())js";

constexpr wchar_t kSize[] =
    LR"js((() => {
  const d = document.documentElement, b = document.body;
  if (!b) return "0x0";
  const box = b.getBoundingClientRect();
  const style = getComputedStyle(b);
  const width = Math.max(box.width, b.scrollWidth) + parseFloat(style.marginLeft) +
      parseFloat(style.marginRight);
  const height = Math.max(box.height, b.scrollHeight) + parseFloat(style.marginTop) +
      parseFloat(style.marginBottom);
  return Math.ceil(width) + "x" + Math.ceil(height);
})())js";

}  // namespace

ExtensionPopup::~ExtensionPopup() {
  Hide();
  if (hwnd_) DestroyWindow(hwnd_);
}

bool ExtensionPopup::Create(HWND owner, HINSTANCE instance, Callbacks callbacks) {
  owner_ = owner;
  callbacks_ = std::move(callbacks);
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, owner,
                       nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  return true;
}

bool ExtensionPopup::CreateDocked(HWND parent, HINSTANCE instance, Callbacks callbacks) {
  owner_ = parent;
  callbacks_ = std::move(callbacks);
  docked_ = true;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  return CreateWindowExW(0, kClass, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, nullptr,
                         instance, this) != nullptr;
}

void ExtensionPopup::ShowDocked(const std::wstring& url, const RECT& rect) {
  Hide();
  if (!hwnd_) return;
  url_ = url;
  alive_ = std::make_shared<int>(0);
  visible_ = true;
  MoveDocked(rect);
  if (!callbacks_.make_view(
          hwnd_, EventsFor(url),
          [this, alive = std::weak_ptr<int>(alive_), url](std::unique_ptr<ExtensionView> view) {
            if (alive.expired() || !view) {
              if (!alive.expired()) PostMessageW(hwnd_, kClose, 0, 0);
              return;
            }
            OnMade(std::move(view), url);
          })) {
    Hide();
    return;
  }
  ShowWindow(hwnd_, SW_SHOWNA);
}

void ExtensionPopup::MoveDocked(const RECT& rect) {
  if (!hwnd_ || !visible_) return;
  const int width = static_cast<int>(rect.right - rect.left);
  const int height = static_cast<int>(rect.bottom - rect.top);
  SetWindowPos(hwnd_, HWND_TOP, rect.left, rect.top, width, height, SWP_NOACTIVATE);
  if (view_) view_->SetBounds(0, 0, width, height);
}

void ExtensionPopup::Show(const std::wstring& url, POINT corner, bool at_right, bool below,
                          int room, UINT dpi, const Theme& theme) {
  Hide();
  if (!hwnd_) return;
  url_ = url;
  corner_ = corner;
  at_right_ = at_right;
  below_ = below;
  room_ = room;
  dpi_ = dpi;
  measured_ = 0;
  alive_ = std::make_shared<int>(0);
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme.field_border, sizeof(theme.field_border));
  visible_ = true;
  SetSize(kStartWidth, kStartHeight);
  if (!callbacks_.make_view(
          hwnd_, EventsFor(url),
          [this, alive = std::weak_ptr<int>(alive_), url](std::unique_ptr<ExtensionView> view) {
            if (alive.expired() || !view) {
              if (!alive.expired()) PostMessageW(hwnd_, kClose, 0, 0);
              return;
            }
            OnMade(std::move(view), url);
          })) {
    Hide();
    return;
  }
  ShowWindow(hwnd_, SW_SHOW);
  SetActiveWindow(hwnd_);
}

ExtensionView::Events ExtensionPopup::EventsFor(const std::wstring& url) {
  const std::wstring origin = url.substr(0, url.find(L'/', url.find(L"//") + 2) + 1);
  ExtensionView::Events events;
  // Other pages open in a tab.
  events.on_navigating = [this, origin](const std::wstring& to) {
    if (std::wstring_view(to).starts_with(origin)) return true;
    if (IsWebUrl(to)) callbacks_.on_open(to);
    return false;
  };
  events.on_new_window = [this, origin](const std::wstring& to) {
    if (IsWebUrl(to) || std::wstring_view(to).starts_with(origin)) callbacks_.on_open(to);
  };
  // The name of the window, which screen readers say: the title of the page of the extension.
  events.on_title = [this](const std::wstring& title) {
    if (hwnd_) SetWindowTextW(hwnd_, title.c_str());
  };
  events.on_close = [this] { PostMessageW(hwnd_, kClose, 0, 0); };
  events.on_escape = [this] { PostMessageW(hwnd_, kClose, 0, 0); };
  return events;
}

void ExtensionPopup::OnMade(std::unique_ptr<ExtensionView> view, const std::wstring& url) {
  view_ = std::move(view);
  view_->HideEngineUi();
  SetSize(kStartWidth, kStartHeight);
  view_->SetVisible(true);
  // The usual way to run a script first does not reach the pages of extensions.
  view_->Call(L"Page.enable", L"{}");
  view_->Call(L"Page.addScriptToEvaluateOnNewDocument",
              L"{\"source\":" + ToJsonString(kShim) + L"}",
              [this, alive = std::weak_ptr<int>(alive_), url](std::optional<std::wstring>) {
                if (!alive.expired() && view_) view_->Navigate(url);
              });
  if (docked_) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    view_->SetBounds(0, 0, static_cast<int>(client.right), static_cast<int>(client.bottom));
    return;  // as large as its part of the window, and the focus stays where it is
  }
  view_->Focus();
  SetTimer(hwnd_, kMeasureTimer, kMeasureMs, nullptr);
}

void ExtensionPopup::Measure() {
  if (!view_) return;
  if (++measured_ > kMeasures) KillTimer(hwnd_, kMeasureTimer);
  view_->RunScript(
      kSize, [this, alive = std::weak_ptr<int>(alive_)](std::optional<std::wstring> json) {
        if (alive.expired() || !json) return;
        int width = 0;
        int height = 0;
        if (swscanf(json->c_str(), L"\"%dx%d\"", &width, &height) == 2 && width > 0 && height > 0) {
          SetSize(width, height);
        }
      });
}

void ExtensionPopup::SetSize(int width, int height) {
  const UINT dpi = GetDpiForWindow(hwnd_);
  const int wide = Scale(std::clamp(width, kMinSide, kMaxWidth), dpi);
  const int high = std::min(Scale(std::clamp(height, kMinSide, kMaxHeight), dpi), room_);
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromPoint(corner_, MONITOR_DEFAULTTONEAREST), &monitor);
  const int left = std::max(static_cast<int>(corner_.x) - (at_right_ ? wide : 0),
                            static_cast<int>(monitor.rcWork.left));
  SetWindowPos(hwnd_, nullptr, left, static_cast<int>(corner_.y) - (below_ ? 0 : high), wide, high,
               SWP_NOACTIVATE | SWP_NOZORDER);
  if (view_) view_->SetBounds(0, 0, wide, high);
}

void ExtensionPopup::Hide() {
  if (!visible_) return;
  visible_ = false;
  alive_.reset();
  KillTimer(hwnd_, kMeasureTimer);
  if (!docked_ && GetActiveWindow() == hwnd_) SetActiveWindow(owner_);
  ShowWindow(hwnd_, SW_HIDE);
  url_.clear();
  if (docked_ && callbacks_.on_hidden) callbacks_.on_hidden();
  view_.reset();
}

LRESULT ExtensionPopup::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_TIMER:
      Measure();
      return 0;
    case kClose:
      Hide();
      return 0;
    case WM_ACTIVATE:
      // Later: closing the view moves the focus.
      if (LOWORD(wparam) == WA_INACTIVE && visible_) PostMessageW(hwnd_, kClose, 0, 0);
      return 0;
    case WM_SETFOCUS:
      if (view_) view_->Focus();
      return 0;
    case WM_CLOSE:  // Alt+F4 is about the program
      Hide();
      PostMessageW(owner_, WM_CLOSE, 0, 0);
      return 0;
    default:
      return DefWindowProcW(hwnd_, message, wparam, lparam);
  }
}

LRESULT CALLBACK ExtensionPopup::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self =
        static_cast<ExtensionPopup*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<ExtensionPopup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && message == WM_NCDESTROY) {  // with the window that owns it
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    self->hwnd_ = nullptr;
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return self ? self->OnMessage(message, wparam, lparam)
              : DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
