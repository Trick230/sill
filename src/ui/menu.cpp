#include "ui/menu.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "ui/back_buffer.h"
#include "ui/frame_clock.h"
#include "ui/mouse_watch.h"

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
constexpr int kMaxList = 380;  // high

enum Timer : UINT_PTR { kFadeTimer = 1, kChildTimer, kHoverTimer };
constexpr float kFadeSeconds = 0.083f;
constexpr UINT kChildMs = 200;
constexpr UINT kOwnerKey = WM_APP + 1;  // 0 for one that ends it

constexpr wchar_t kGlyphCheck[] = L"\uE73E";
constexpr wchar_t kGlyphMore[] = L"\uE76C";

}  // namespace

Menu::~Menu() {
  child_.reset();
  accessible_.reset();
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
  accessible_ = std::make_unique<Accessible>(
      hwnd_, kAccessibleMenu,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke =
                             [this](const AccessibleItem& item) {
                               if (visible_) Choose(static_cast<size_t>(item.which));
                             },
                         .focus = [this]() -> std::optional<AccessibleItem> {
                           if (!visible_ || hover_ == kNone) return std::nullopt;
                           AccessibleItem item;
                           item.which = static_cast<int>(hover_);
                           return item;
                         }});
  return true;
}

std::vector<AccessibleItem> Menu::AccessibleItems() const {
  std::vector<AccessibleItem> out;
  if (!visible_) return out;
  for (size_t i = 0; i < items_.size(); ++i) {
    const MenuItem& item = items_[i];
    if (item.id == 0) continue;
    const RECT row = RowRect(i);
    std::wstring help = item.keys;
    if (item.checked) help = help.empty() ? L"Checked" : L"Checked, " + help;
    if (!item.children.empty()) help = help.empty() ? L"Has a submenu" : help + L", has a submenu";
    out.push_back({.kind = 0,
                   .which = static_cast<int>(i),
                   .role = AccessibleRole::kMenuItem,
                   .name = item.text,
                   .help = std::move(help),
                   .rect = row,
                   .selected = i == hover_,
                   .on = item.checked,
                   .offscreen = row.bottom <= 0 || row.top >= Height(),
                   .enabled = item.enabled});
  }
  return out;
}

void Menu::ShowList(std::vector<MenuItem> items, const RECT& control, UINT dpi, const Theme& theme,
                    bool motion, Done done) {
  Finish(std::nullopt);
  if (!hwnd_ || items.empty()) {
    if (done) done(std::nullopt);
    return;
  }
  dpi_ = dpi;
  theme_ = theme;
  motion_ = motion;
  done_ = std::move(done);
  list_ = true;
  min_width_ = static_cast<int>(control.right - control.left);
  Open(std::move(items), control, false);
  WatchMouse(hwnd_, true);
}

void Menu::ArmLater() {
  constexpr uint64_t kArmMs = 500;
  armed_at_ = GetTickCount64() + kArmMs;
}

void Menu::OnPageKey(const std::wstring& key) {
  if (!visible_) return;
  struct Name {
    const wchar_t* name;
    UINT key;
  };
  constexpr Name kNames[] = {{L"ArrowDown", VK_DOWN}, {L"ArrowUp", VK_UP},
                             {L"ArrowLeft", VK_LEFT}, {L"ArrowRight", VK_RIGHT},
                             {L"Enter", VK_RETURN},   {L"Escape", VK_ESCAPE},
                             {L"Home", VK_HOME},      {L"End", VK_END},
                             {L"PageUp", VK_PRIOR},   {L"PageDown", VK_NEXT}};
  for (const Name& name : kNames) {
    if (key == name.name) {
      OnKey(name.key);
      return;
    }
  }
  if (key == L"Tab") {
    Finish(std::nullopt);
  } else if (key == L" " && (!list_ || typed_.empty())) {
    OnKey(VK_SPACE);
  } else if (key.size() == 1) {
    Type(key[0]);
  }
}

void Menu::Type(wchar_t c) {
  constexpr uint64_t kTypeMs = 1'000;
  const uint64_t now = GetTickCount64();
  if (now - typed_at_ > kTypeMs) typed_.clear();
  typed_at_ = now;
  typed_ += c;
  const auto starts = [this](const MenuItem& item) {
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, item.text.c_str(),
                           static_cast<int>(std::min(item.text.size(), typed_.size())),
                           typed_.c_str(), static_cast<int>(typed_.size()), nullptr, nullptr,
                           0) == CSTR_EQUAL;
  };
  // The same letter again goes on to the next one.
  const bool same =
      std::ranges::all_of(typed_, [this](wchar_t other) { return other == typed_[0]; });
  if (same) typed_.resize(1);
  const size_t count = items_.size();
  const size_t from = hover_ == kNone ? count - 1 : hover_;
  for (size_t i = same ? 1 : 0; i <= count; ++i) {
    const size_t at = (from + i) % count;
    if (IsChoice(at) && starts(items_[at])) {
      SetHover(at);
      Reveal(at);
      return;
    }
  }
}

void Menu::Reveal(size_t index) {
  if (index == kNone) return;
  const RECT row = RowRect(index);
  const int bottom = Height() - S(kPad);
  if (row.top < S(kPad)) scroll_ -= S(kPad) - static_cast<int>(row.top);
  if (row.bottom > bottom) scroll_ += static_cast<int>(row.bottom) - bottom;
  InvalidateRect(hwnd_, nullptr, FALSE);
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
  list_ = false;
  min_width_ = 0;
  Open(std::move(items), {point.x, point.y, point.x, point.y}, false);
  WatchMouse(hwnd_, true);
}

bool Menu::Contains(POINT point) const {
  RECT rect{};
  if (visible_ && GetWindowRect(hwnd_, &rect) && PtInRect(&rect, point)) return true;
  return child_ && child_->Contains(point);
}

void Menu::OnMouseElsewhere(HRAWINPUT input) {
  POINT point;
  if (IsPress(input, &point) && !Contains(point)) Finish(std::nullopt, false);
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
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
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
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
  pressed_ = false;
  scroll_ = 0;
  room_ = 0;
  typed_.clear();
  width_ = Width();
  const POINT near_point{beside.left, beside.top};
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromPoint(near_point, MONITOR_DEFAULTTONEAREST), &monitor);
  const RECT& work = monitor.rcWork;
  if (list_) {
    const int below = static_cast<int>(work.bottom - beside.bottom) - S(4);
    const int above = static_cast<int>(beside.top - work.top) - S(4);
    room_ = std::clamp(std::max(below, above), S(4 * kRow), S(kMaxList));
    const int height = Height();
    ShowAt(std::clamp(static_cast<int>(beside.left), static_cast<int>(work.left),
                      std::max(static_cast<int>(work.right) - width_, static_cast<int>(work.left))),
           height <= below || below >= above ? static_cast<int>(beside.bottom) + S(2)
                                             : static_cast<int>(beside.top) - height - S(2),
           height);
    const auto checked = std::ranges::find_if(items_, &MenuItem::checked);
    if (checked != items_.end()) {
      SetHover(static_cast<size_t>(checked - items_.begin()));
      // In the middle when it can be.
      const RECT row = RowRect(hover_);
      scroll_ = std::clamp(static_cast<int>(row.top) - height / 2, 0, FullHeight() - height);
    }
    return;
  }
  room_ = static_cast<int>(work.bottom - work.top);
  const int height = Height();
  int left = static_cast<int>(beside.right);
  int top = static_cast<int>(beside.top) - (is_child ? S(kPad) : 0);
  if (left + width_ > work.right) left = static_cast<int>(beside.left) - width_;
  if (top + height > work.bottom) {
    top = is_child ? static_cast<int>(work.bottom) - height : static_cast<int>(beside.top) - height;
  }
  left = std::max(left, static_cast<int>(work.left));
  top = std::max(top, static_cast<int>(work.top));
  ShowAt(left, top, height);
}

void Menu::ShowAt(int left, int top, int height) {
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  alpha_ = motion_ ? 0 : 255;
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
  if (alpha_ < 255) FrameClock::Start(hwnd_, kFadeTimer);
  visible_ = true;
  SetWindowPos(hwnd_, HWND_TOP, left, top, width_, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (accessible_) accessible_->Opened();
}

void Menu::Close() {
  if (child_) child_->Close();
  child_row_ = kNone;
  if (!visible_) return;
  visible_ = false;
  tracking_ = false;
  if (!parent_) WatchMouse(hwnd_, false);
  FrameClock::Stop(hwnd_, kFadeTimer);
  KillTimer(hwnd_, kChildTimer);
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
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
    marks |= item.checked || !item.glyph.empty();
  }
  const int wanted =
      static_cast<int>(std::ceil(widest)) + 2 * S(kPad + kLead) + (marks ? S(kMark) : 0) + 1;
  const int least = list_ ? min_width_ : S(kMinWidth);
  return std::clamp(wanted, least, std::max(least, S(kMaxWidth)));
}

int Menu::Height() const {
  const int full = FullHeight();
  return room_ > 0 ? std::min(full, room_) : full;
}

int Menu::FullHeight() const {
  int height = 2 * S(kPad);
  for (size_t i = 0; i < items_.size(); ++i) height += RowHeight(i);
  return height;
}

RECT Menu::RowRect(size_t index) const {
  int top = S(kPad) - scroll_;
  for (size_t i = 0; i < index; ++i) top += RowHeight(i);
  return {S(kPad), top, width_ - S(kPad), top + RowHeight(index)};
}

size_t Menu::RowAt(POINT point) const {
  if (point.y < S(kPad) || point.y >= Height() - S(kPad)) return kNone;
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
  fades_.Aim(index == kNone ? 0 : index + 1, motion_);
  if (motion_) {
    tick_ = 0;
    SecondsSince(tick_);
    FrameClock::Start(hwnd_, kHoverTimer);
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (accessible_ && index != kNone) accessible_->FocusChanged();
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
      Reveal(hover_);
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
    case VK_HOME:
    case VK_END:
      hover_ = kNone;
      Step(key == VK_HOME ? 1 : -1);
      return true;
    case VK_PRIOR:
    case VK_NEXT:
      for (int i = 0; i < 8; ++i) {
        const size_t last = items_.size() - 1;
        if (hover_ != kNone && (key == VK_NEXT ? hover_ == last : hover_ == 0)) break;
        Step(key == VK_NEXT ? 1 : -1);
      }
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
    alpha_ = FadedIn(alpha_, kFadeSeconds);
    SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
    if (alpha_ == 255) FrameClock::Stop(hwnd_, kFadeTimer);
  } else if (timer == kHoverTimer) {
    if (!fades_.Step(SecondsSince(tick_))) FrameClock::Stop(hwnd_, kHoverTimer);
    InvalidateRect(hwnd_, nullptr, FALSE);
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
  // The row of an open submenu stays lit.
  const float shown = item.enabled && child_row_ == index ? 1.0f : fades_.Of(index + 1);
  if (shown > 0) {
    painter_.FillRound(row, static_cast<float>(S(metrics::kButtonRadius)),
                       Faded(theme_.hover, shown));
  }
  const bool marks = std::ranges::any_of(
      items_, [](const MenuItem& one) { return one.checked || !one.glyph.empty(); });
  int left = static_cast<int>(row.left) + S(kLead);
  if (marks) {
    if (!item.glyph.empty()) {
      painter_.Text(item.glyph, {left - S(4), row.top, left + S(kMark) - S(8), row.bottom},
                    TextStyle::kIcon, item.enabled ? theme_.text_muted : theme_.text_faint,
                    TextAlign::kCenter);
    } else if (item.checked) {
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
      painter_.PushClip({0, S(kPad), area.right, area.bottom - S(kPad)});
      for (size_t i = 0; i < items_.size(); ++i) {
        const RECT row = RowRect(i);
        if (row.top >= area.bottom) break;
        if (row.bottom > 0) PaintRow(i);
      }
      painter_.PopClip();
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT Menu::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  if (LRESULT result = 0; accessible_ && accessible_->OnMessage(message, wparam, lparam, &result)) {
    return result;
  }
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
      if (!list_ && wparam >= VK_LEFT && wparam <= VK_DOWN && GetFocus() != hwnd_) {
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
    case WM_MOUSEWHEEL:
      scroll_ = std::clamp(scroll_ - GET_WHEEL_DELTA_WPARAM(wparam) * S(3 * kRow) / WHEEL_DELTA, 0,
                           std::max(FullHeight() - Height(), 0));
      InvalidateRect(hwnd_, nullptr, FALSE);
      return 0;
    case WM_CHAR:
      if (list_) Type(static_cast<wchar_t>(wparam));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      KillTimer(hwnd_, kChildTimer);
      SetHover(kNone);
      return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
      pressed_ = GetTickCount64() >= armed_at_;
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
