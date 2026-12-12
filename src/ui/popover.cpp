#include "ui/popover.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <utility>

#include "core/url_input.h"
#include "ui/back_buffer.h"
#include "ui/frame_clock.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillPopover";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND

// Device-independent pixels.
constexpr int kWidth = 320;
constexpr int kPad = 6;
constexpr int kHeader = 34;
constexpr int kItem = 46;
// Of a page where the items are movable, which is as wide as its names need.
constexpr int kSlimItem = 32;
constexpr int kSlimHeader = 30;
constexpr int kSlimLeast = 170;
constexpr int kSlimMost = 280;
constexpr int kFooter = 34;
constexpr int kSide = 34;
constexpr int kDragThreshold = 6;

template <typename T>
void MoveOne(std::vector<T>& list, size_t from, size_t to) {
  const auto at = [&](size_t i) { return list.begin() + static_cast<std::ptrdiff_t>(i); };
  if (from < to) std::rotate(at(from), at(from + 1), at(to + 1));
  if (to < from) std::rotate(at(to), at(from), at(from + 1));
}

enum Timer : UINT_PTR { kFadeTimer = 1, kLeaveTimer, kHoverTimer, kSlideTimer };
constexpr float kSlideSeconds = 0.035f;  // in which a third of the way is left
constexpr float kFadeSeconds = 0.1f;
constexpr UINT kBriefMs = 5'000;
constexpr UINT kAgainMs = 1'000;
constexpr uint64_t kJustMs = 250;

}  // namespace

Popover::~Popover() {
  accessible_.reset();
  if (hwnd_) DestroyWindow(hwnd_);
}

bool Popover::Create(HWND owner, HINSTANCE instance) {
  owner_ = owner;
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
      hwnd_, kAccessibleList,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke = [this](const AccessibleItem& item) { InvokeAccessible(item); },
                         .focus = [this]() -> std::optional<AccessibleItem> {
                           if (!visible_ || GetFocus() != hwnd_ || hover_.part == Part::kNone)
                             return std::nullopt;
                           AccessibleItem item;
                           item.kind = static_cast<int>(hover_.part);
                           item.which = static_cast<int>(hover_.index);
                           return item;
                         }});
  return true;
}

std::vector<AccessibleItem> Popover::AccessibleItems() const {
  using Role = AccessibleRole;
  std::vector<AccessibleItem> out;
  if (!visible_) return out;
  RECT client{};
  GetClientRect(hwnd_, &client);
  // Its parts are of the kinds of Part.
  out.push_back({.kind = 0,
                 .which = 0,
                 .role = Role::kHeading,
                 .name = page_.title,
                 .rect = {client.left, client.top, client.right, ItemRect(0).top}});
  if (page_.items.empty()) {
    out.push_back(
        {.kind = 0, .which = 1, .role = Role::kText, .name = page_.empty, .rect = ItemRect(0)});
  }
  for (size_t i = 0; i < ItemCount(); ++i) {
    const PopoverItem& item = page_.items[i];
    const int which = static_cast<int>(i);
    out.push_back({.kind = static_cast<int>(Part::kItem),
                   .which = which,
                   .role = Role::kListItem,
                   .name = item.text,
                   .help = item.detail,
                   .rect = ItemRect(i),
                   .selected = hover_ == Hit{Part::kItem, i}});
    if (!item.side.empty()) {
      out.push_back({.kind = static_cast<int>(Part::kSide),
                     .which = which,
                     .role = Role::kButton,
                     .name = item.side_name,
                     .help = item.text,
                     .rect = SideRect(i)});
    }
  }
  if (HasAll()) {
    out.push_back({.kind = static_cast<int>(Part::kAll),
                   .which = 0,
                   .role = Role::kButton,
                   .name = page_.all,
                   .rect = AllRect()});
  }
  return out;
}

void Popover::InvokeAccessible(const AccessibleItem& item) {
  const auto part = static_cast<Part>(item.kind);
  if (!visible_ || part == Part::kNone) return;
  if (part != Part::kAll && static_cast<size_t>(item.which) >= ItemCount()) return;
  Click({part, static_cast<size_t>(item.which)});
}

void Popover::Show(PopoverPage page, const Place& place, const Theme& theme, bool brief,
                   bool motion) {
  if (!hwnd_) return;
  EndDrag(false);
  page_ = std::move(page);
  place_ = place;
  theme_ = theme;
  brief_ = brief;
  motion_ = motion;
  hover_ = pressed_ = {};
  offsets_.clear();
  raised_ = kNone;
  MeasureWidth();
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  if (!visible_) alpha_ = motion ? 0 : 255;
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
  if (alpha_ < 255) FrameClock::Start(hwnd_, kFadeTimer);
  if (brief) {
    SetTimer(hwnd_, kLeaveTimer, kBriefMs, nullptr);
  } else {
    KillTimer(hwnd_, kLeaveTimer);
  }
  visible_ = true;
  Arrange(SWP_SHOWWINDOW);
  if (accessible_) accessible_->Changed();
  if (!brief) {
    SetActiveWindow(hwnd_);
    SetFocus(hwnd_);
  }
}

void Popover::Update(PopoverPage page) {
  if (!visible_) return;
  EndDrag(false);
  page_ = std::move(page);
  // The same ones after a drag: the last of them still slides into its place.
  if (!page_.movable || offsets_.size() != page_.items.size()) {
    offsets_.clear();
    raised_ = kNone;
  }
  MeasureWidth();
  if (hover_.index >= ItemCount()) SetHover({});
  if (accessible_) accessible_->Changed();
  Arrange(0);
}

void Popover::Arrange(UINT flags) {
  const int width = width_;
  const int height = Height();
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  // The one with the button, when the window is on two.
  const POINT inside{place_.corner.x - (place_.at_right ? 1 : 0), place_.corner.y};
  GetMonitorInfoW(MonitorFromPoint(inside, MONITOR_DEFAULTTONEAREST), &monitor);
  const int wanted = static_cast<int>(place_.corner.x) - (place_.at_right ? width : 0);
  const int left = std::max(std::min(wanted, static_cast<int>(monitor.rcWork.right) - width),
                            static_cast<int>(monitor.rcWork.left));
  const int top = static_cast<int>(place_.corner.y) - (place_.below ? 0 : height);
  SetWindowPos(hwnd_, nullptr, left, top, width, height, SWP_NOACTIVATE | SWP_NOZORDER | flags);
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popover::Hide(bool focus_owner) {
  if (!visible_) return;
  EndDrag(false);
  visible_ = false;
  hidden_at_ = GetTickCount64();
  FrameClock::Stop(hwnd_, kFadeTimer);
  KillTimer(hwnd_, kLeaveTimer);
  FrameClock::Stop(hwnd_, kHoverTimer);
  FrameClock::Stop(hwnd_, kSlideTimer);
  offsets_.clear();
  raised_ = kNone;
  fades_.Clear();
  // Otherwise Windows may give the focus to another program.
  if (focus_owner && GetActiveWindow() == hwnd_) SetActiveWindow(owner_);
  ShowWindow(hwnd_, SW_HIDE);
  pointer_inside_ = false;
  page_ = {};
}

bool Popover::JustHidden() const { return !brief_ && GetTickCount64() - hidden_at_ < kJustMs; }

int Popover::Row() const { return S(page_.movable ? kSlimItem : kItem); }

int Popover::Header() const { return page_.movable ? kSlimHeader : kHeader; }

int Popover::Right() const { return page_.movable ? width_ - S(kPad) : S(kWidth - kPad); }

void Popover::MeasureWidth() {
  width_ = S(kWidth);
  if (!page_.movable) return;
  const int lead = 2 * S(kPad + metrics::kRowLead);
  float widest = painter_.Line(page_.title, TextStyle::kStrong, place_.dpi).width;
  const auto icon = static_cast<float>(S(metrics::kIcon + metrics::kRowLead));
  for (size_t i = 0; i < ItemCount(); ++i) {
    widest = std::max(
        widest, icon + painter_.Line(page_.items[i].text, TextStyle::kBody, place_.dpi).width);
  }
  width_ = std::clamp(static_cast<int>(std::ceil(widest)) + lead + 1, S(kSlimLeast), S(kSlimMost));
}

bool Popover::HasAll() const {
  if (page_.all.empty() || !page_.movable) return !page_.all.empty();
  const int room = place_.room - S(2 * kPad + Header());
  return static_cast<int>(page_.items.size()) * Row() > room;
}

size_t Popover::ItemCount() const {
  const int room = place_.room - S(2 * kPad + Header() + (HasAll() ? kFooter : 0));
  return std::min(page_.items.size(), static_cast<size_t>(std::max(room / Row(), 1)));
}

int Popover::Height() const {
  // With nothing in it there is a row for saying so.
  const int rows = std::max(static_cast<int>(ItemCount()), 1);
  return S(2 * kPad + Header() + (HasAll() ? kFooter : 0)) + rows * Row();
}

RECT Popover::ItemRect(size_t index) const {
  const int top = S(kPad + Header()) + static_cast<int>(index) * Row();
  return {S(kPad), top, Right(), top + Row()};
}

RECT Popover::SideRect(size_t index) const {
  const RECT item = ItemRect(index);
  return {item.right - S(kSide), item.top, item.right, item.bottom};
}

RECT Popover::AllRect() const {
  const int bottom = Height() - S(kPad);
  return {S(kPad), bottom - S(kFooter), Right(), bottom};
}

Popover::Hit Popover::HitTest(POINT point) const {
  const RECT all = AllRect();
  if (HasAll() && PtInRect(&all, point)) return {Part::kAll, 0};
  for (size_t i = 0; i < ItemCount(); ++i) {
    const RECT item = ItemRect(i);
    if (!PtInRect(&item, point)) continue;
    if (page_.items[i].plain) return {};
    const RECT side = SideRect(i);
    const bool on_side = !page_.items[i].side.empty() && PtInRect(&side, point);
    return {on_side ? Part::kSide : Part::kItem, i};
  }
  return {};
}

void Popover::SetHover(Hit hit) {
  if (hover_ == hit) return;
  hover_ = hit;
  // A button at the side lights its item too, so they are one fade.
  const bool none = hit.part == Part::kNone;
  fades_.Aim(none ? 0 : (uint64_t{hit.part == Part::kAll ? 2u : 1u} << 32) + hit.index + 1,
             motion_);
  if (motion_) {
    tick_ = 0;
    SecondsSince(tick_);
    FrameClock::Start(hwnd_, kHoverTimer);
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (accessible_ && hit.part != Part::kNone) accessible_->FocusChanged();
}

void Popover::Click(Hit hit) {
  if (hit.part == Part::kNone || !clicked_) return;
  // What the button does is seen here; the rest leads elsewhere.
  const bool turns = hit.part == Part::kItem && hit.index < page_.items.size() &&
                     page_.items[hit.index].toggle >= 0;
  if (hit.part == Part::kSide || turns) {  // stays, to show what it did
    // What comes under the pointer at the second click of a double one was not meant.
    const uint64_t now = GetTickCount64();
    if (now - side_at_ < GetDoubleClickTime()) return;
    side_at_ = now;
  } else {
    Hide();
  }
  clicked_(hit.part, hit.index);
}

void Popover::MoveItem(size_t from, size_t to) {
  // Each is drawn where it was, and slides from there.
  MoveOne(page_.items, from, to);
  MoveOne(offsets_, from, to);
  const auto row = static_cast<float>(Row());
  for (size_t i = std::min(from, to); i <= std::max(from, to); ++i) {
    if (i != to) offsets_[i] += from < to ? row : -row;
  }
  offsets_[to] -= (static_cast<float>(to) - static_cast<float>(from)) * row;
  Slide();
}

void Popover::Slide() {
  if (motion_) {
    slide_tick_ = 0;
    SecondsSince(slide_tick_);
    FrameClock::Start(hwnd_, kSlideTimer);
  } else {
    for (size_t i = 0; i < offsets_.size(); ++i) {
      if (!dragging_ || i != drag_to_) offsets_[i] = 0;
    }
    if (!dragging_) raised_ = kNone;
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popover::OnSlide() {
  const float left = std::exp(-SecondsSince(slide_tick_) / kSlideSeconds);
  bool moving = false;
  for (size_t i = 0; i < offsets_.size(); ++i) {
    if (dragging_ && i == drag_to_) continue;  // that one is with the pointer
    offsets_[i] *= left;
    if (std::abs(offsets_[i]) < 0.5f) offsets_[i] = 0;
    moving |= offsets_[i] != 0;
  }
  if (!moving) {
    FrameClock::Stop(hwnd_, kSlideTimer);
    if (!dragging_) raised_ = kNone;
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

bool Popover::DragTo(POINT point) {
  if (!page_.movable || pressed_.part != Part::kItem) return false;
  if (!dragging_) {
    if (std::abs(static_cast<int>(point.y - pressed_at_.y)) < S(kDragThreshold)) return true;
    dragging_ = true;
    drag_to_ = pressed_.index;
    offsets_.resize(page_.items.size());
  }
  // It goes with the pointer, held where it was pressed, and takes the place it covers most of.
  const int row = Row();
  const int last = static_cast<int>(ItemCount()) - 1;
  const int top =
      std::clamp(static_cast<int>(pressed_.index) * row + static_cast<int>(point.y - pressed_at_.y),
                 0, last * row);
  const auto to = static_cast<size_t>((top + row / 2) / row);
  if (to != drag_to_) {
    const size_t from = std::exchange(drag_to_, to);
    MoveItem(from, to);
  }
  offsets_[to] = static_cast<float>(top - static_cast<int>(to) * row);
  raised_ = to;
  SetHover({Part::kItem, to});
  InvalidateRect(hwnd_, nullptr, FALSE);
  return true;
}

void Popover::EndDrag(bool keep) {
  if (!page_.movable) return;
  const size_t from = std::exchange(pressed_, {}).index;
  const bool dragged = std::exchange(dragging_, false);
  if (GetCapture() == hwnd_) ReleaseCapture();
  if (!dragged) return;
  raised_ = keep ? drag_to_ : from;
  Slide();
  if (from == drag_to_) return;
  if (keep && moved_) {
    moved_(from, drag_to_);
  } else {
    MoveItem(drag_to_, from);
  }
}

void Popover::OnContextMenu(POINT point) {
  if (!page_.movable || !menu_ || dragging_) return;
  Hit hit = hover_;
  if (point.x == -1 && point.y == -1) {  // from the keyboard
    if (hit.part != Part::kItem) return;
    const RECT item = ItemRect(hit.index);
    point = {(item.left + item.right) / 2, (item.top + item.bottom) / 2};
    ClientToScreen(hwnd_, &point);
  } else {
    POINT inside = point;
    ScreenToClient(hwnd_, &inside);
    hit = HitTest(inside);
  }
  if (hit.part == Part::kItem) menu_(hit.index, point);
}

bool Popover::OnKey(UINT key) {
  if (dragging_) {
    if (key == VK_ESCAPE) EndDrag(false);
    return true;
  }
  if (key == VK_ESCAPE) {
    Hide();
    return true;
  }
  if (key == VK_RETURN) {
    Click(hover_);
    return true;
  }
  if (key != VK_DOWN && key != VK_UP) return false;
  // The items, and the row at the end when there is one.
  const int count = static_cast<int>(ItemCount());
  const int places = count + (HasAll() ? 1 : 0);
  if (places == 0) return true;
  int now = key == VK_DOWN ? -1 : 0;
  if (hover_.part == Part::kAll) {
    now = places - 1;
  } else if (hover_.part != Part::kNone) {
    now = static_cast<int>(hover_.index);
  }
  const int next = (now + (key == VK_DOWN ? 1 : places - 1)) % places;
  if (next == count) {
    SetHover({Part::kAll, 0});
  } else {
    SetHover({Part::kItem, static_cast<size_t>(next)});
  }
  return true;
}

void Popover::OnTimer(UINT_PTR timer) {
  if (timer == kFadeTimer) {
    alpha_ = FadedIn(alpha_, kFadeSeconds);
    SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
    if (alpha_ == 255) FrameClock::Stop(hwnd_, kFadeTimer);
  } else if (timer == kHoverTimer) {
    if (!fades_.Step(SecondsSince(tick_))) FrameClock::Stop(hwnd_, kHoverTimer);
    if (!dragging_) InvalidateRect(hwnd_, nullptr, FALSE);  // not drawn meanwhile
  } else if (timer == kSlideTimer) {
    OnSlide();
  } else if (timer == kLeaveTimer) {
    if (pointer_inside_) {
      SetTimer(hwnd_, kLeaveTimer, kAgainMs, nullptr);
    } else {
      Hide();
    }
  }
}

void Popover::PaintItem(size_t index) {
  const PopoverItem& item = page_.items[index];
  RECT rect = ItemRect(index);
  if (index < offsets_.size()) OffsetRect(&rect, 0, static_cast<int>(std::lround(offsets_[index])));
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  const bool lit = hover_.part != Part::kAll && hover_.part != Part::kNone && hover_.index == index;
  if (index == raised_) {  // above the others, until it is in its place
    painter_.FillRound(rect, radius, Color(theme_.field));
    painter_.FillRound(rect, radius, dragging_ ? theme_.selected : theme_.hover);
  } else if (const float shown = fades_.Of((uint64_t{1} << 32) + index + 1);
             shown > 0 && !dragging_) {
    painter_.FillRound(rect, radius, Faded(theme_.hover, shown));
  }
  const int size = S(metrics::kIcon);
  const int left = static_cast<int>(rect.left) + S(metrics::kRowLead);
  const int middle = static_cast<int>(rect.top + rect.bottom) / 2;
  const RECT icon{left, middle - size / 2, left + size, middle - size / 2 + size};
  if (!item.glyph.empty()) {
    painter_.Text(item.glyph, icon, TextStyle::kIcon, theme_.text_muted, TextAlign::kCenter);
  } else if (const IconImage* image = icons_.Get(item.icon_url, size)) {
    painter_.Image(image->pixels.data(), image->size, icon);
  } else {
    const std::wstring host = DisplayHost(item.icon_url);
    const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
    const IconImage& tile = icons_.Tile(theme_.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
    painter_.Image(tile.pixels.data(), tile.size, icon, 0.09f);
    painter_.Text(std::wstring_view(&letter, 1), icon, TextStyle::kTile, theme_.text_muted,
                  TextAlign::kCenter);
  }
  const int start = left + size + S(metrics::kRowLead);
  const int end = item.side.empty() && item.toggle < 0 ? static_cast<int>(rect.right) - S(8)
                                                       : static_cast<int>(SideRect(index).left);
  if (item.detail.empty()) {  // one line, in the middle
    painter_.Text(item.text, {start, rect.top, end, rect.bottom}, TextStyle::kBody, theme_.text,
                  TextAlign::kLeft);
  } else {
    painter_.Text(item.text, {start, rect.top + S(5), end, middle + S(2)}, TextStyle::kBody,
                  theme_.text, TextAlign::kLeft);
  }
  if (item.toggle >= 0) {
    // A small switch, in the colours of the text.
    const RECT side = SideRect(index);
    const float width = static_cast<float>(S(28));
    const float height = static_cast<float>(S(16));
    const float right = static_cast<float>(side.right) - static_cast<float>(S(6));
    const float top = static_cast<float>(middle) - height / 2;
    const bool on = item.toggle > 0;
    painter_.FillRoundF(right - width, top, right, top + height, height / 2,
                        on ? theme_.text : theme_.selected);
    const float knob = height - static_cast<float>(S(4));
    const float knob_left =
        on ? right - knob - static_cast<float>(S(2)) : right - width + static_cast<float>(S(2));
    painter_.FillRoundF(knob_left, top + static_cast<float>(S(2)), knob_left + knob,
                        top + static_cast<float>(S(2)) + knob, knob / 2,
                        on ? Color(theme_.field) : theme_.text_muted);
  }
  painter_.Text(item.detail, {start, middle + S(1), end, rect.bottom - S(5)}, TextStyle::kSmall,
                theme_.text_muted, TextAlign::kLeft);
  if (!item.side.empty()) {
    const bool on_side = lit && hover_.part == Part::kSide;
    if (on_side) painter_.FillRound(SideRect(index), radius, theme_.selected);
    painter_.Text(item.side, SideRect(index), TextStyle::kIcon,
                  on_side ? theme_.text : theme_.text_muted, TextAlign::kCenter);
  }
  if (item.progress >= 0) {
    const auto from = static_cast<float>(start);
    const auto to = static_cast<float>(end);
    const auto bottom = static_cast<float>(rect.bottom - S(2));
    const auto line = static_cast<float>(S(2));
    painter_.FillRoundF(from, bottom - line, to, bottom, line / 2, theme_.selected);
    painter_.FillRoundF(from, bottom - line, from + (to - from) * std::min(item.progress, 1.0f),
                        bottom, line / 2, theme_.text);
  }
}

void Popover::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, place_.dpi)) {
      painter_.Clear(Color(theme_.field));
      const int lead = S(kPad + metrics::kRowLead);
      painter_.Text(page_.title, {lead, S(kPad), width_ - lead, S(kPad + Header())},
                    TextStyle::kStrong, theme_.text, TextAlign::kLeft);
      if (page_.items.empty()) {
        RECT row = ItemRect(0);
        row.left = lead;
        painter_.Text(page_.empty, row, TextStyle::kBody, theme_.text_muted, TextAlign::kLeft);
      }
      for (size_t i = 0; i < ItemCount(); ++i) {
        if (i != raised_) PaintItem(i);
      }
      if (raised_ < ItemCount()) PaintItem(raised_);
      if (HasAll()) {
        const RECT all = AllRect();
        const bool lit = hover_.part == Part::kAll;
        if (const float shown = fades_.Of(uint64_t{2} << 32 | 1); shown > 0) {
          painter_.FillRound(all, static_cast<float>(S(metrics::kButtonRadius)),
                             Faded(theme_.hover, shown));
        }
        painter_.Text(page_.all, all, TextStyle::kBody, lit ? theme_.text : theme_.text_muted,
                      TextAlign::kCenter);
      }
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT Popover::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
  if (LRESULT result = 0; accessible_ && accessible_->OnMessage(message, wparam, lparam, &result)) {
    return result;
  }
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
      if (LOWORD(wparam) == WA_INACTIVE && !brief_) Hide(false);
      return 0;
    case WM_MOUSEACTIVATE:
      if (brief_) return MA_NOACTIVATE;
      break;
    case WM_KEYDOWN:
      if (OnKey(static_cast<UINT>(wparam))) return 0;
      break;
    case WM_MOUSEMOVE:
      if (!pointer_inside_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        pointer_inside_ = TrackMouseEvent(&track) != FALSE;
      }
      if (const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)}; !DragTo(point)) {
        SetHover(HitTest(point));
      }
      return 0;
    case WM_MOUSELEAVE:
      pointer_inside_ = false;
      SetHover({});
      return 0;
    case WM_LBUTTONDOWN:
      pressed_at_ = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      pressed_ = HitTest(pressed_at_);
      if (page_.movable && pressed_.part == Part::kItem) SetCapture(hwnd_);
      return 0;
    case WM_CAPTURECHANGED:
      EndDrag(false);
      return 0;
    case WM_CONTEXTMENU:
      OnContextMenu({GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)});
      return 0;
    case WM_LBUTTONUP: {
      const Hit hit = HitTest({GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)});
      if (dragging_) {
        EndDrag(true);
        return 0;
      }
      const Hit pressed = std::exchange(pressed_, {});
      if (GetCapture() == hwnd_) ReleaseCapture();
      if (pressed == hit) Click(hit);
      return 0;
    }
    case WM_CLOSE:  // Alt+F4 is about the program
      Hide();
      PostMessageW(owner_, WM_CLOSE, 0, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK Popover::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self = static_cast<Popover*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<Popover*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
