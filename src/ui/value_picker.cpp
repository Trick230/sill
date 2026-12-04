#include "ui/value_picker.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <utility>

#include "ui/back_buffer.h"
#include "ui/frame_clock.h"
#include "ui/motion_allowed.h"
#include "ui/mouse_watch.h"

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillValuePicker";
constexpr DWORD kCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kBorderColor = 34;       // DWMWA_BORDER_COLOR
constexpr int kRoundCorners = 2;         // DWMWCP_ROUND

// Device-independent pixels.
constexpr int kPad = 10;
constexpr int kHeader = 34;
constexpr int kNames = 24;
constexpr int kCell = 36;
constexpr int kMonthWidth = 84;
constexpr int kMonthHeight = 44;
constexpr int kTimeWidth = 60;
constexpr int kTimeRow = 32;
constexpr int kTimeRows = 8;
constexpr int kFooter = 34;
constexpr int kArrow = 30;
constexpr int kShade = 200;
constexpr int kHue = 16;
constexpr int kGap = 10;

constexpr int kWeeks = 6;

enum Timer : UINT_PTR { kFadeTimer = 1, kHoverTimer };
constexpr float kFadeSeconds = 0.1f;

constexpr wchar_t kGlyphEarlier[] = L"\uE76B";
constexpr wchar_t kGlyphLater[] = L"\uE76C";

constexpr const wchar_t* kMonths[] = {L"January",   L"February", L"March",    L"April",
                                      L"May",       L"June",     L"July",     L"August",
                                      L"September", L"October",  L"November", L"December"};
constexpr const wchar_t* kWeekdays[] = {L"Mo", L"Tu", L"We", L"Th", L"Fr", L"Sa", L"Su"};

uint32_t Pixel(float hue, float saturation, float value) {
  const float part = hue * 6;
  const auto channel = [&](float shift) {
    const float k = std::fmod(shift + part, 6.0f);
    const float c = value - value * saturation * std::clamp(std::min(k, 4 - k), 0.0f, 1.0f);
    return static_cast<uint32_t>(std::lround(c * 255));
  };
  return 0xFF000000u | (channel(5) << 16) | (channel(3) << 8) | channel(1);
}

uint64_t KeyOf(int part, int index) {
  return (static_cast<uint64_t>(part) << 32) + static_cast<uint32_t>(index) + 1;
}

Day Today() {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  return {now.wYear, now.wMonth, now.wDay};
}

}  // namespace

ValuePicker::~ValuePicker() {
  accessible_.reset();
  if (hwnd_) DestroyWindow(hwnd_);
}

bool ValuePicker::Create(HWND owner, HINSTANCE instance) {
  owner_ = owner;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClass, L"", WS_POPUP,
                       0, 0, 0, 0, owner, nullptr, instance, this)) {
    return false;
  }
  DwmSetWindowAttribute(hwnd_, kCornerPreference, &kRoundCorners, sizeof(kRoundCorners));
  accessible_ = std::make_unique<Accessible>(
      hwnd_, 0,
      Accessible::Source{.items = [this] { return AccessibleItems(); },
                         .invoke =
                             [this](const AccessibleItem& item) {
                               if (visible_)
                                 Click({.part = static_cast<Part>(item.which), .index = 0});
                             },
                         .focus = nullptr});
  return true;
}

// What it is for, with the value chosen, and the buttons under it. The keys stay with the page,
// which passes them on, so the value is also said as it changes.
std::vector<AccessibleItem> ValuePicker::AccessibleItems() const {
  std::vector<AccessibleItem> out;
  if (!visible_) return out;
  RECT all{};
  GetClientRect(hwnd_, &all);
  out.push_back({.kind = 0,
                 .which = static_cast<int>(Part::kNone),
                 .role = AccessibleRole::kText,
                 .name = request_.kind == Kind::kColor ? L"Colour"
                         : HasDays()                   ? L"Calendar"
                                                       : L"Time",
                 .help = Value(),
                 .rect = all});
  if (request_.kind != Kind::kColor) {
    out.push_back({.kind = 0,
                   .which = static_cast<int>(Part::kClear),
                   .role = AccessibleRole::kButton,
                   .name = L"Clear",
                   .rect = FooterRect(Part::kClear)});
    out.push_back({.kind = 0,
                   .which = static_cast<int>(Part::kNow),
                   .role = AccessibleRole::kButton,
                   .name = HasDays() ? L"Today" : L"Now",
                   .rect = FooterRect(Part::kNow)});
  }
  return out;
}

void ValuePicker::Show(const PickRequest& request, const RECT& anchor, UINT dpi, const Theme& theme,
                       Put put) {
  Hide();
  if (!hwnd_) return;
  request_ = request;
  put_ = std::move(put);
  dpi_ = dpi;
  theme_ = theme;
  hover_ = drag_ = {};
  motion_ = MotionAllowed();
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
  hex_.clear();
  cleared_ = touched_ = false;
  wchar_t first[2]{};
  GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, first, ARRAYSIZE(first));
  first_weekday_ = first[0] >= L'0' && first[0] <= L'6' ? first[0] - L'0' : 0;
  Read(request.value);
  DwmSetWindowAttribute(hwnd_, kBorderColor, &theme_.field_border, sizeof(theme_.field_border));
  const SIZE size = Size();
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor);
  const RECT& work = monitor.rcWork;
  int left = std::min(static_cast<int>(anchor.left), static_cast<int>(work.right - size.cx));
  int top = static_cast<int>(anchor.bottom) + S(4);
  if (top + size.cy > work.bottom) top = static_cast<int>(anchor.top - size.cy) - S(4);
  left = std::max(left, static_cast<int>(work.left));
  top = std::max(top, static_cast<int>(work.top));
  visible_ = true;
  alpha_ = motion_ ? 0 : 255;
  SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
  if (alpha_ < 255) FrameClock::Start(hwnd_, kFadeTimer);
  SetWindowPos(hwnd_, HWND_TOP, left, top, size.cx, size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  WatchMouse(hwnd_, true);
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (accessible_) {
    accessible_->Changed();
    accessible_->Opened();
    accessible_->Announce(Value(), false);
  }
}

void ValuePicker::OnPageKey(const std::wstring& key) {
  if (!visible_) return;
  struct Name {
    const wchar_t* name;
    UINT key;
  };
  constexpr Name kKeys[] = {{L"ArrowDown", VK_DOWN}, {L"ArrowUp", VK_UP},
                            {L"ArrowLeft", VK_LEFT}, {L"ArrowRight", VK_RIGHT},
                            {L"Enter", VK_RETURN},   {L"Escape", VK_ESCAPE},
                            {L"PageUp", VK_PRIOR},   {L"PageDown", VK_NEXT},
                            {L"Backspace", VK_BACK}, {L"Tab", VK_RETURN}};
  for (const Name& name : kKeys) {
    if (key == name.name) {
      OnKey(name.key);
      return;
    }
  }
  if (key.size() == 1) OnChar(key[0]);
}

void ValuePicker::Hide() { Finish(true); }

void ValuePicker::Finish(bool changed) {
  if (!visible_) return;
  visible_ = false;
  tracking_ = false;
  FrameClock::Stop(hwnd_, kFadeTimer);
  FrameClock::Stop(hwnd_, kHoverTimer);
  fades_.Clear();
  if (GetCapture() == hwnd_) ReleaseCapture();
  WatchMouse(hwnd_, false);
  ShowWindow(hwnd_, SW_HIDE);
  const Put put = std::exchange(put_, nullptr);
  if (!put) return;
  if (!touched_) {
    put(std::nullopt, true);
  } else {
    put(changed ? Value() : request_.value, true);
  }
}

void ValuePicker::Read(const std::wstring& value) {
  const Day today = Today();
  has_day_ = has_time_ = false;
  day_ = today;
  SYSTEMTIME now{};
  GetLocalTime(&now);
  minutes_ = now.wHour * 60 + now.wMinute;
  std::optional<Day> day;
  if (request_.kind == Kind::kDate) day = ParseDay(value);
  if (request_.kind == Kind::kMonth) day = ParseMonth(value);
  if (request_.kind == Kind::kWeek) {
    if (const auto week = ParseWeek(value)) day = MondayOf(*week);
  }
  std::wstring_view time = value;
  if (request_.kind == Kind::kDateTime) {
    const size_t split = value.find(L'T');
    day = ParseDay(std::wstring_view(value).substr(0, split));
    time = split == std::wstring::npos ? std::wstring_view()
                                       : std::wstring_view(value).substr(split + 1);
  }
  if (day) {
    day_ = *day;
    has_day_ = true;
  }
  if (HasTime()) {
    if (const auto minutes = ParseTimeOfDay(time)) {
      minutes_ = *minutes;
      has_time_ = true;
    }
  }
  shown_ = day_;
  hour_scroll_ = std::clamp(minutes_ / 60 - kTimeRows / 2, 0, 24 - kTimeRows);
  minute_scroll_ = std::clamp(minutes_ % 60 - kTimeRows / 2, 0, 60 - kTimeRows);
  if (request_.kind != Kind::kColor) return;
  const unsigned long rgb = value.size() == 7 ? std::wcstoul(value.c_str() + 1, nullptr, 16) : 0;
  const float r = static_cast<float>((rgb >> 16) & 255) / 255;
  const float g = static_cast<float>((rgb >> 8) & 255) / 255;
  const float b = static_cast<float>(rgb & 255) / 255;
  const float most = std::max({r, g, b});
  const float range = most - std::min({r, g, b});
  color_ = {0, most > 0 ? range / most : 0, most};
  if (range > 0) {
    float hue = most == r ? (g - b) / range : most == g ? (b - r) / range + 2 : (r - g) / range + 4;
    if (hue < 0) hue += 6;
    color_.hue = hue / 6;
  }
}

std::wstring ValuePicker::Value() const {
  if (cleared_) return {};
  switch (request_.kind) {
    case Kind::kDate:
      return has_day_ ? DayText(day_) : std::wstring();
    case Kind::kMonth:
      return has_day_ ? MonthText(day_) : std::wstring();
    case Kind::kWeek:
      return has_day_ ? WeekText(IsoWeek(day_)) : std::wstring();
    case Kind::kTime:
      return has_time_ ? TimeOfDayText(minutes_) : std::wstring();
    case Kind::kDateTime:
      return has_day_ ? DayText(day_) + L'T' + TimeOfDayText(minutes_) : std::wstring();
    case Kind::kColor: {
      constexpr wchar_t kHex[] = L"0123456789abcdef";
      const uint32_t pixel = Pixel(color_.hue, color_.saturation, color_.value);
      std::wstring text = L"#";
      for (int shift = 20; shift >= 0; shift -= 4) text += kHex[(pixel >> shift) & 15];
      return text;
    }
    default:
      return request_.value;
  }
}

void ValuePicker::Change() {
  touched_ = true;
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (accessible_) {
    accessible_->Changed();
    accessible_->Announce(Value(), false);
  }
  if (put_) put_(Value(), false);
}

bool ValuePicker::HasDays() const {
  return request_.kind == Kind::kDate || request_.kind == Kind::kWeek ||
         request_.kind == Kind::kDateTime;
}

bool ValuePicker::HasTime() const {
  return request_.kind == Kind::kTime || request_.kind == Kind::kDateTime;
}

Day ValuePicker::CellDay(int index) const {
  if (request_.kind == Kind::kMonth) return {shown_.year, index + 1, 1};
  const Day first{shown_.year, shown_.month, 1};
  return AddDays(first, index - (Weekday(first) - first_weekday_ + 7) % 7);
}

bool ValuePicker::IsAllowed(int cell) const { return IsDayAllowed(CellDay(cell)); }

bool ValuePicker::IsTimeAllowed(int minutes) const {
  if (request_.kind != Kind::kTime) return true;
  const std::wstring text = TimeOfDayText(minutes);
  return (request_.min.empty() || text >= request_.min.substr(0, 5)) &&
         (request_.max.empty() || text <= request_.max.substr(0, 5));
}

bool ValuePicker::IsDayAllowed(const Day& day) const {
  if (day.year < 1 || day.year > 9'999) return false;
  // All of them are written so that the order of the text is that of time.
  const std::wstring text = request_.kind == Kind::kMonth  ? MonthText(day)
                            : request_.kind == Kind::kWeek ? WeekText(IsoWeek(day))
                                                           : DayText(day);
  return (request_.min.empty() || text >= request_.min.substr(0, text.size())) &&
         (request_.max.empty() || text <= request_.max.substr(0, text.size()));
}

SIZE ValuePicker::Size() const {
  if (request_.kind == Kind::kColor) {
    return {S(kShade + 2 * kPad), S(kShade + kHue + 3 * kGap + kFooter) + S(kPad)};
  }
  int width = 0;
  int height = 0;
  if (request_.kind == Kind::kMonth) {
    width = 3 * kMonthWidth + 2 * kPad;
    height = kPad + kHeader + 4 * kMonthHeight + kFooter + kPad;
  } else if (HasDays()) {
    width = 7 * kCell + 2 * kPad;
    height = kPad + kHeader + kNames + kWeeks * kCell + kFooter + kPad;
  }
  if (HasTime()) {
    width += 2 * kTimeWidth + (width == 0 ? 2 * kPad : kPad);
    if (height == 0) height = kPad + kTimeRows * kTimeRow + kFooter + kPad;
  }
  return {S(width), S(height)};
}

RECT ValuePicker::HeaderRect(Part part) const {
  const int width = request_.kind == Kind::kMonth ? 3 * kMonthWidth : 7 * kCell;
  const int top = S(kPad);
  const int bottom = S(kPad + kHeader);
  switch (part) {
    case Part::kMuchEarlier:
      return {S(kPad), top, S(kPad + kArrow), bottom};
    case Part::kEarlier:
      return {S(kPad + kArrow), top, S(kPad + 2 * kArrow), bottom};
    case Part::kLater:
      return {S(kPad + width - 2 * kArrow), top, S(kPad + width - kArrow), bottom};
    case Part::kMuchLater:
      return {S(kPad + width - kArrow), top, S(kPad + width), bottom};
    default:
      return {S(kPad + 2 * kArrow), top, S(kPad + width - 2 * kArrow), bottom};
  }
}

RECT ValuePicker::CellRect(int index) const {
  if (request_.kind == Kind::kMonth) {
    const int left = kPad + (index % 3) * kMonthWidth;
    const int top = kPad + kHeader + (index / 3) * kMonthHeight;
    return {S(left), S(top), S(left + kMonthWidth), S(top + kMonthHeight)};
  }
  const int left = kPad + (index % 7) * kCell;
  const int top = kPad + kHeader + kNames + (index / 7) * kCell;
  return {S(left), S(top), S(left + kCell), S(top + kCell)};
}

RECT ValuePicker::TimeRect(bool minutes) const {
  const int left = (HasDays() ? 7 * kCell + 2 * kPad : kPad) + (minutes ? kTimeWidth : 0);
  return {S(left), S(kPad), S(left + kTimeWidth), S(kPad + kTimeRows * kTimeRow)};
}

RECT ValuePicker::FooterRect(Part part) const {
  const SIZE size = Size();
  const int top = static_cast<int>(size.cy) - S(kPad + kFooter) + S(4);
  const int width = (static_cast<int>(size.cx) - 2 * S(kPad)) / 2;
  const int left = part == Part::kClear ? S(kPad) : S(kPad) + width;
  return {left, top, left + width, top + S(kFooter - 2)};
}

RECT ValuePicker::ShadeRect() const {
  return {S(kPad), S(kPad), S(kPad) + S(kShade), S(kPad) + S(kShade)};
}

RECT ValuePicker::HueRect() const {
  const int top = S(kPad + kShade + kGap);
  return {S(kPad), top, S(kPad) + S(kShade), top + S(kHue)};
}

ValuePicker::Spot ValuePicker::HitTest(POINT point) const {
  const auto in = [point](const RECT& rect) { return PtInRect(&rect, point) != FALSE; };
  if (request_.kind == Kind::kColor) {
    if (in(ShadeRect())) return {Part::kShade, 0};
    if (in(HueRect())) return {Part::kHue, 0};
    return {};
  }
  for (const Part part : {Part::kClear, Part::kNow}) {
    if (in(FooterRect(part))) return {part, 0};
  }
  if (HasDays() || request_.kind == Kind::kMonth) {
    for (const Part part : {Part::kEarlier, Part::kMuchEarlier, Part::kLater, Part::kMuchLater}) {
      const bool double_one = part == Part::kMuchEarlier || part == Part::kMuchLater;
      if (request_.kind == Kind::kMonth && double_one) continue;
      if (in(HeaderRect(part))) return {part, 0};
    }
    const int cells = request_.kind == Kind::kMonth ? 12 : 7 * kWeeks;
    for (int i = 0; i < cells; ++i) {
      if (in(CellRect(i))) return IsAllowed(i) ? Spot{Part::kCell, i} : Spot{};
    }
  }
  if (HasTime()) {
    for (const bool minutes : {false, true}) {
      const RECT column = TimeRect(minutes);
      if (!in(column)) continue;
      const int row = static_cast<int>(point.y - column.top) / S(kTimeRow);
      const int index = row + (minutes ? minute_scroll_ : hour_scroll_);
      if (index < (minutes ? 60 : 24)) return {minutes ? Part::kMinute : Part::kHour, index};
    }
  }
  return {};
}

void ValuePicker::Click(Spot spot) {
  const bool months = request_.kind == Kind::kMonth;
  switch (spot.part) {
    case Part::kEarlier:
      shown_ = AddMonths(shown_, months ? -12 : -1);
      break;
    case Part::kLater:
      shown_ = AddMonths(shown_, months ? 12 : 1);
      break;
    case Part::kMuchEarlier:
      shown_ = AddMonths(shown_, -12);
      break;
    case Part::kMuchLater:
      shown_ = AddMonths(shown_, 12);
      break;
    case Part::kCell:
      day_ = CellDay(spot.index);
      shown_ = day_;
      has_day_ = true;
      cleared_ = false;
      Change();
      if (!HasTime()) Finish(true);
      return;
    case Part::kHour:
    case Part::kMinute: {
      const int minutes = spot.part == Part::kHour ? spot.index * 60 + minutes_ % 60
                                                   : minutes_ / 60 * 60 + spot.index;
      if (!IsTimeAllowed(minutes) || (HasDays() && !IsDayAllowed(day_))) return;
      minutes_ = minutes;
      has_time_ = true;
      has_day_ = true;
      cleared_ = false;
      Change();
      return;
    }
    case Part::kClear:
      cleared_ = touched_ = true;
      Finish(true);
      return;
    case Part::kNow: {
      SYSTEMTIME now{};
      GetLocalTime(&now);
      const int minutes = now.wHour * 60 + now.wMinute;
      if (!IsTimeAllowed(minutes) || (request_.kind != Kind::kTime && !IsDayAllowed(Today()))) {
        return;
      }
      day_ = shown_ = Today();
      minutes_ = minutes;
      has_day_ = has_time_ = touched_ = true;
      cleared_ = false;
      Finish(true);
      return;
    }
    default:
      return;
  }
  shown_.year = std::clamp(shown_.year, 1, 9'998);
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void ValuePicker::DragColor(POINT point) {
  const auto part = [](LONG at, LONG from, LONG to) {
    return std::clamp(static_cast<float>(at - from) / static_cast<float>(std::max(to - from, 1L)),
                      0.0f, 1.0f);
  };
  if (drag_.part == Part::kShade) {
    const RECT r = ShadeRect();
    color_.saturation = part(point.x, r.left, r.right - 1);
    color_.value = 1 - part(point.y, r.top, r.bottom - 1);
  } else {
    const RECT r = HueRect();
    color_.hue = std::min(part(point.x, r.left, r.right - 1), 0.999f);
  }
  hex_.clear();
  Change();
}

void ValuePicker::OnKey(UINT key) {
  if (key == VK_ESCAPE) {
    Finish(false);
    return;
  }
  if (key == VK_RETURN) {
    // Where it already is, unless that may not be chosen.
    if (!touched_ && (request_.kind == Kind::kColor || !IsTimeAllowed(minutes_) ||
                      (request_.kind != Kind::kTime && !IsDayAllowed(day_)))) {
      Finish(true);
      return;
    }
    has_day_ |= HasDays() || request_.kind == Kind::kMonth;
    has_time_ = HasTime();
    touched_ = true;
    Finish(true);
    return;
  }
  if (key == VK_BACK && !hex_.empty()) {
    hex_.pop_back();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return;
  }
  const bool months = request_.kind == Kind::kMonth;
  if (HasDays() || months) {
    Day next = day_;
    if (key == VK_LEFT) next = months ? AddMonths(day_, -1) : AddDays(day_, -1);
    if (key == VK_RIGHT) next = months ? AddMonths(day_, 1) : AddDays(day_, 1);
    if (key == VK_UP) next = months ? AddMonths(day_, -3) : AddDays(day_, -7);
    if (key == VK_DOWN) next = months ? AddMonths(day_, 3) : AddDays(day_, 7);
    if (key == VK_PRIOR) next = AddMonths(day_, months ? -12 : -1);
    if (key == VK_NEXT) next = AddMonths(day_, months ? 12 : 1);
    if (next == day_ || next.year < 1 || next.year > 9'998 || !IsDayAllowed(next)) return;
    day_ = shown_ = next;
    has_day_ = true;
    cleared_ = false;
    Change();
  } else if (request_.kind == Kind::kTime) {
    const int step = key == VK_UP      ? -1
                     : key == VK_DOWN  ? 1
                     : key == VK_PRIOR ? -60
                     : key == VK_NEXT  ? 60
                                       : 0;
    if (step == 0) return;
    const int minutes = (minutes_ + step + 24 * 60) % (24 * 60);
    if (!IsTimeAllowed(minutes)) return;
    minutes_ = minutes;
    hour_scroll_ = std::clamp(minutes_ / 60 - kTimeRows / 2, 0, 24 - kTimeRows);
    minute_scroll_ = std::clamp(minutes_ % 60 - kTimeRows / 2, 0, 60 - kTimeRows);
    has_time_ = true;
    cleared_ = false;
    Change();
  }
}

void ValuePicker::OnChar(wchar_t c) {
  if (request_.kind != Kind::kColor || !std::iswxdigit(c)) return;
  if (hex_.size() >= 6) hex_.clear();
  hex_ += static_cast<wchar_t>(std::towlower(c));
  if (hex_.size() == 6) {
    Read(L'#' + hex_);
    Change();
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void ValuePicker::SetHover(Spot spot) {
  if (spot == hover_) return;
  hover_ = spot;
  fades_.Aim(spot.part == Part::kNone ? 0 : KeyOf(static_cast<int>(spot.part), spot.index),
             motion_);
  if (motion_) {
    tick_ = 0;
    SecondsSince(tick_);
    FrameClock::Start(hwnd_, kHoverTimer);
  }
  InvalidateRect(hwnd_, nullptr, FALSE);
}

void ValuePicker::PaintDays() {
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  const bool months = request_.kind == Kind::kMonth;
  const auto arrow = [&](Part part, const wchar_t* glyph, bool twice) {
    const RECT rect = HeaderRect(part);
    const bool lit = hover_.part == part;
    if (const float shown = fades_.Of(KeyOf(static_cast<int>(part), 0)); shown > 0) {
      painter_.FillRound(rect, radius, Faded(theme_.hover, shown));
    }
    const Color color = lit ? theme_.text : theme_.text_muted;
    if (!twice) {
      painter_.Text(glyph, rect, TextStyle::kIcon, color, TextAlign::kCenter);
      return;
    }
    const int shift = S(4);
    painter_.Text(glyph, {rect.left - shift, rect.top, rect.right - shift, rect.bottom},
                  TextStyle::kIcon, color, TextAlign::kCenter);
    painter_.Text(glyph, {rect.left + shift, rect.top, rect.right + shift, rect.bottom},
                  TextStyle::kIcon, color, TextAlign::kCenter);
  };
  if (!months) {
    arrow(Part::kMuchEarlier, kGlyphEarlier, true);
    arrow(Part::kMuchLater, kGlyphLater, true);
  }
  arrow(Part::kEarlier, kGlyphEarlier, false);
  arrow(Part::kLater, kGlyphLater, false);
  const std::wstring year = std::to_wstring(shown_.year);
  painter_.Text(months ? year : kMonths[shown_.month - 1] + (L' ' + year), HeaderRect(Part::kNone),
                TextStyle::kStrong, theme_.text, TextAlign::kCenter);
  const Day today = Today();
  const int cells = months ? 12 : 7 * kWeeks;
  if (!months) {
    for (int i = 0; i < 7; ++i) {
      RECT name = CellRect(i);
      name.bottom = name.top;
      name.top -= S(kNames);
      painter_.Text(kWeekdays[(i + first_weekday_) % 7], name, TextStyle::kSmall, theme_.text_faint,
                    TextAlign::kCenter);
    }
  }
  for (int i = 0; i < cells; ++i) {
    const Day day = CellDay(i);
    RECT cell = CellRect(i);
    const bool here = months || day.month == shown_.month;
    bool chosen = has_day_ && !cleared_ &&
                  (months ? day.year == day_.year && day.month == day_.month : day == day_);
    if (request_.kind == Kind::kWeek && has_day_ && !cleared_) {
      const Week a = IsoWeek(day);
      const Week b = IsoWeek(day_);
      chosen = a.year == b.year && a.week == b.week;
    }
    InflateRect(&cell, -S(2), -S(2));
    if (chosen) {
      painter_.FillRound(cell, radius, theme_.text);
    } else if (const float shown = fades_.Of(KeyOf(static_cast<int>(Part::kCell), i)); shown > 0) {
      painter_.FillRound(cell, radius, Faded(theme_.hover, shown));
    } else if (!months && day == today) {
      painter_.StrokeRound(cell, radius, theme_.text_faint);
    }
    const Color color = chosen          ? Color(theme_.solid)
                        : !IsAllowed(i) ? Faded(theme_.text_faint, 0.5f)
                        : here          ? theme_.text
                                        : theme_.text_faint;
    const std::wstring text =
        months ? std::wstring(kMonths[i]).substr(0, 3) : std::to_wstring(day.day);
    painter_.Text(text, cell, TextStyle::kBody, color, TextAlign::kCenter);
  }
}

void ValuePicker::PaintTime(bool minutes) {
  const RECT column = TimeRect(minutes);
  const int scroll = minutes ? minute_scroll_ : hour_scroll_;
  const int chosen = minutes ? minutes_ % 60 : minutes_ / 60;
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  for (int row = 0; row < kTimeRows; ++row) {
    const int index = row + scroll;
    if (index >= (minutes ? 60 : 24)) break;
    const int top = static_cast<int>(column.top) + row * S(kTimeRow);
    RECT cell{column.left, top, column.right, top + S(kTimeRow)};
    InflateRect(&cell, -S(3), -S(1));
    const bool on = index == chosen && !cleared_;
    const Spot spot{minutes ? Part::kMinute : Part::kHour, index};
    if (on) {
      painter_.FillRound(cell, radius, theme_.text);
    } else if (const float shown = fades_.Of(KeyOf(static_cast<int>(spot.part), spot.index));
               shown > 0) {
      painter_.FillRound(cell, radius, Faded(theme_.hover, shown));
    }
    const std::wstring text = TimeOfDayText(index).substr(3);
    painter_.Text(text, cell, TextStyle::kBody, on ? Color(theme_.solid) : theme_.text,
                  TextAlign::kCenter);
  }
}

void ValuePicker::PaintColor() {
  const RECT shade = ShadeRect();
  const int side = static_cast<int>(shade.right - shade.left);
  shade_.resize(static_cast<size_t>(side) * static_cast<size_t>(side));
  for (int y = 0; y < side; ++y) {
    for (int x = 0; x < side; ++x) {
      shade_[static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)] =
          Pixel(color_.hue, static_cast<float>(x) / static_cast<float>(side - 1),
                1 - static_cast<float>(y) / static_cast<float>(side - 1));
    }
  }
  painter_.Image(shade_.data(), side, shade);
  const RECT bar = HueRect();
  hue_.resize(shade_.size());
  for (int x = 0; x < side; ++x) {
    const uint32_t pixel = Pixel(static_cast<float>(x) / static_cast<float>(side), 1, 1);
    for (int y = 0; y < side; ++y) {
      hue_[static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)] = pixel;
    }
  }
  painter_.PushClip(bar);
  painter_.Image(hue_.data(), side, {bar.left, bar.top, bar.left + side, bar.top + side});
  painter_.PopClip();
  const uint32_t pixel = Pixel(color_.hue, color_.saturation, color_.value);
  const Color chosen(static_cast<BYTE>(pixel >> 16), static_cast<BYTE>(pixel >> 8),
                     static_cast<BYTE>(pixel), 255);
  const auto knob = [&](float x, float y, Color fill) {
    const auto radius = static_cast<float>(S(8));
    painter_.FillRoundF(x - radius, y - radius, x + radius, y + radius, radius,
                        Color(255, 255, 255, 255));
    const float inner = radius - static_cast<float>(S(2));
    painter_.FillRoundF(x - inner, y - inner, x + inner, y + inner, inner, fill);
  };
  const auto wide = static_cast<float>(side - 1);
  knob(static_cast<float>(shade.left) + color_.saturation * wide,
       static_cast<float>(shade.top) + (1 - color_.value) * wide, chosen);
  const uint32_t pure = Pixel(color_.hue, 1, 1);
  knob(static_cast<float>(bar.left) + color_.hue * wide,
       static_cast<float>(bar.top + bar.bottom) / 2,
       Color(static_cast<BYTE>(pure >> 16), static_cast<BYTE>(pure >> 8), static_cast<BYTE>(pure),
             255));
  const int top = static_cast<int>(bar.bottom) + S(kGap);
  const RECT swatch{S(kPad), top, S(kPad) + S(kFooter), top + S(kFooter)};
  painter_.FillRound(swatch, static_cast<float>(S(metrics::kButtonRadius)), chosen);
  painter_.Text(hex_.empty() || hex_.size() == 6 ? Value() : L'#' + hex_,
                {swatch.right + S(kGap), swatch.top, S(kPad + kShade), swatch.bottom},
                TextStyle::kBody, theme_.text, TextAlign::kLeft);
}

void ValuePicker::PaintFooter() {
  const auto button = [this](Part part, const wchar_t* text) {
    const RECT rect = FooterRect(part);
    const bool lit = hover_.part == part;
    if (const float shown = fades_.Of(KeyOf(static_cast<int>(part), 0)); shown > 0) {
      painter_.FillRound(rect, static_cast<float>(S(metrics::kButtonRadius)),
                         Faded(theme_.hover, shown));
    }
    painter_.Text(text, rect, TextStyle::kBody, lit ? theme_.text : theme_.text_muted,
                  TextAlign::kCenter);
  };
  button(Part::kClear, L"Clear");
  button(Part::kNow, request_.kind == Kind::kMonth  ? L"This month"
                     : request_.kind == Kind::kWeek ? L"This week"
                     : request_.kind == Kind::kDate ? L"Today"
                                                    : L"Now");
}

void ValuePicker::Paint() {
  PAINTSTRUCT ps;
  const HDC dc = BeginPaint(hwnd_, &ps);
  RECT area{};
  GetClientRect(hwnd_, &area);
  if (visible_ && area.right > 0 && area.bottom > 0) {
    const BackBuffer buffer(dc, area);
    if (buffer && painter_.Begin(buffer.dc(), area, dpi_)) {
      painter_.Clear(Color(theme_.field));
      if (request_.kind == Kind::kColor) {
        PaintColor();
      } else {
        if (HasDays() || request_.kind == Kind::kMonth) PaintDays();
        if (HasTime()) {
          PaintTime(false);
          PaintTime(true);
        }
        PaintFooter();
      }
      painter_.End();
      GdiFlush();
      buffer.Present();
    }
  }
  EndPaint(hwnd_, &ps);
}

LRESULT ValuePicker::OnMessage(UINT message, WPARAM wparam, LPARAM lparam) {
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
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_INPUT: {
      POINT press;
      RECT rect{};
      if (visible_ && IsPress(reinterpret_cast<HRAWINPUT>(lparam), &press) &&
          GetWindowRect(hwnd_, &rect) && !PtInRect(&rect, press)) {
        Finish(true);
      }
      break;
    }
    case WM_KEYDOWN:
      OnKey(static_cast<UINT>(wparam));
      return 0;
    case WM_CHAR:
      OnChar(static_cast<wchar_t>(wparam));
      return 0;
    case WM_MOUSEMOVE:
      if (drag_.part != Part::kNone) {
        DragColor(point);
        return 0;
      }
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      SetHover(HitTest(point));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      SetHover({});
      return 0;
    case WM_TIMER:
      if (wparam == kFadeTimer) {
        alpha_ = FadedIn(alpha_, kFadeSeconds);
        SetLayeredWindowAttributes(hwnd_, 0, static_cast<BYTE>(alpha_), LWA_ALPHA);
        if (alpha_ == 255) FrameClock::Stop(hwnd_, kFadeTimer);
      } else if (wparam == kHoverTimer) {
        if (!fades_.Step(SecondsSince(tick_))) FrameClock::Stop(hwnd_, kHoverTimer);
        InvalidateRect(hwnd_, nullptr, FALSE);
      }
      return 0;
    case WM_MOUSEWHEEL: {
      POINT at = point;
      ScreenToClient(hwnd_, &at);
      const int step = GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -1 : 1;
      const RECT hours = TimeRect(false);
      const RECT minutes = TimeRect(true);
      if (HasTime() && PtInRect(&hours, at)) {
        hour_scroll_ = std::clamp(hour_scroll_ + 2 * step, 0, 24 - kTimeRows);
      } else if (HasTime() && PtInRect(&minutes, at)) {
        minute_scroll_ = std::clamp(minute_scroll_ + 4 * step, 0, 60 - kTimeRows);
      } else if (HasDays() || request_.kind == Kind::kMonth) {
        Click({step > 0 ? Part::kLater : Part::kEarlier, 0});
      }
      InvalidateRect(hwnd_, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const Spot spot = HitTest(point);
      if (spot.part == Part::kShade || spot.part == Part::kHue) {
        drag_ = spot;
        SetCapture(hwnd_);
        DragColor(point);
      } else {
        Click(spot);
      }
      return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
      if (std::exchange(drag_, {}).part != Part::kNone && message == WM_LBUTTONUP) ReleaseCapture();
      return 0;
    case WM_CLOSE:  // Alt+F4 is about the program
      Finish(true);
      PostMessageW(owner_, WM_CLOSE, 0, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT CALLBACK ValuePicker::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_NCCREATE) {
    auto* self =
        static_cast<ValuePicker*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto* self = reinterpret_cast<ValuePicker*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
