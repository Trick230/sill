#include "ui/panel.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <utility>

#include "core/url_input.h"

namespace sill {
namespace {

// Device-independent pixels.
constexpr int kMaxWidth = 760;
constexpr int kSide = 32;
constexpr int kHeader = 84;
constexpr int kSection = 46;
constexpr int kItem = 44;
constexpr int kNote = 34;
constexpr int kBottom = 32;
constexpr int kPad = 12;
constexpr int kButtonHeight = 28;
constexpr int kButtonPad = 12;
constexpr int kSearchWidth = 240;
constexpr int kSearchHeight = 34;
constexpr int kSwitchWidth = 38;
constexpr int kSwitchHeight = 22;
constexpr int kWheelStep = 96;
constexpr size_t kMaxQuery = 100;
constexpr int kCard = 60;
constexpr int kPictures = 108;  // more, for pictures under the text
constexpr int kPictureWidth = 92;
constexpr int kPictureHeight = 60;
constexpr int kPictureText = 24;
constexpr int kPictureGap = 14;
constexpr int kEnter = 10;  // how far a page comes from
constexpr int kBelow = 38;  // more, for the buttons under the text
constexpr int kTile = 30;
constexpr int kNavWidth = 208;
constexpr int kNavNarrow = 52;  // the icons only
constexpr int kNavSide = 14;
constexpr int kNavTop = 112;
constexpr int kNavRow = 32;
constexpr int kNavApart = 18;
constexpr int kMinContent = 360;  // beside the categories
constexpr wchar_t kGlyphSearch[] = L"\uE721";

int Width(const RECT& r) { return static_cast<int>(r.right - r.left); }
int Height(const RECT& r) { return static_cast<int>(r.bottom - r.top); }

}  // namespace

void Panel::Set(PanelPage page, bool fresh) {
  if (page.rows.size() != rows_.size()) {
    selected_ = kNone;  // it would be on another one
  } else if (selected_ != kNone &&
             page.rows[selected_].buttons.size() != rows_[selected_].buttons.size()) {
    selected_button_ = kNone;
  }
  const bool nav_kept = !nav_.empty() && nav_.size() == page.nav.size();
  title_ = std::move(page.title);
  glyph_ = std::move(page.glyph);
  search_ = std::move(page.search);
  nav_title_ = std::move(page.nav_title);
  nav_ = std::move(page.nav);
  rows_ = std::move(page.rows);
  hover_ = {};
  if (fresh) {
    scroll_ = 0;
    selected_ = kNone;
    query_.clear();
  }
  if (selected_ != kNone && !IsSelectable(selected_)) selected_ = kNone;
  Measure();
  SetScroll(scroll_);
  if (fresh) {
    switches_.clear();
    pictures_.clear();
    slides_.clear();
    shown_scroll_.Snap(static_cast<float>(scroll_));
    entered_.Snap(false);
    entered_.GoTo(true);
  }
  hovers_.clear();
  AimMotion(fresh && !nav_kept);
  Changed();
}

void Panel::Clear() {
  rows_ = {};
  nav_ = {};
  below_ = {};
  spots_ = {};
  tops_ = {};
  widths_ = {};
  hover_ = {};
  selected_ = kNone;
}

void Panel::SetLayout(const RECT& area, UINT dpi) {
  const bool same = dpi == dpi_ && Width(area) == Width(area_);
  if (dpi != dpi_) text_widths_.clear();
  area_ = area;
  dpi_ = dpi;
  if (!same) Measure();
  SetScroll(scroll_);
  shown_scroll_.Snap(static_cast<float>(scroll_));
  if (!same) SnapMotion();
}

int Panel::NavWidth() const {
  if (nav_.empty()) return 0;
  return S(IsNavNarrow() ? kNavNarrow : kNavWidth);
}

bool Panel::HasPictures(size_t row) const {
  return !rows_[row].buttons.empty() && rows_[row].buttons[0].picture != Picture::kNone;
}

size_t Panel::PictureColumns(size_t row) const {
  const int lead = S(kPad) + (rows_[row].glyph.empty() ? 0 : S(kTile) + S(kPad));
  const int room = ContentWidth() - lead - S(kPad) + S(kPictureGap);
  return static_cast<size_t>(std::max(1, room / (S(kPictureWidth) + S(kPictureGap))));
}

uint64_t Panel::KeyOf(const Hit& hit) {
  if (hit.nav != kNone) return 1'000'000'000 + hit.nav;
  if (hit.row == kNone) return 0;
  return (hit.row + 1) * 64 + (hit.button == kNone ? 0 : hit.button + 1);
}

float Panel::HoverOf(const Hit& hit) const {
  const auto it = hovers_.find(KeyOf(hit));
  return it == hovers_.end() ? 0.0f : it->second.value();
}

void Panel::SetHover(const Hit& hit) {
  // A row stays lit while one of its buttons is.
  const auto light = [this](const Hit& h, bool on) {
    if (KeyOf(h) == 0) return;
    hovers_[KeyOf(h)].GoTo(on);
    if (h.button != kNone) hovers_[KeyOf({h.row, 0, kNone, kNone})].GoTo(on);
  };
  light(hover_, false);
  hover_ = hit;
  light(hover_, true);
}

RECT Panel::ChoiceRect(size_t row) const {
  for (size_t i = 0; i < rows_[row].buttons.size(); ++i) {
    if (rows_[row].buttons[i].on) return ButtonRect(row, i);
  }
  return {};
}

void Panel::AimMotion(bool at_once) {
  const auto aim = [at_once](Fade& fade, bool is_new, bool on) {
    if (at_once || is_new) fade.Snap(on);
    fade.GoTo(on);
  };
  const auto move = [at_once](Spring& spring, bool is_new, float to) {
    if (at_once || is_new) {
      spring.Snap(to);
    } else {
      spring.GoTo(to);
    }
  };
  for (size_t i = 0; i < rows_.size(); ++i) {
    const PanelRow& row = rows_[i];
    if (row.has_switch) {
      const auto [it, is_new] = switches_.try_emplace(row.action);
      aim(it->second, is_new, row.on);
    }
    if (HasPictures(i)) {
      for (const PanelButton& button : row.buttons) {
        const auto [it, is_new] = pictures_.try_emplace(button.action);
        aim(it->second, is_new, button.on);
      }
    } else if (row.choices && !row.buttons.empty()) {
      const RECT to = ChoiceRect(i);
      if (to.right <= to.left) continue;  // a value that is none of them
      const auto [it, is_new] = slides_.try_emplace(row.buttons[0].action);
      // From the edge of the row, so that a resize does not move it.
      move(it->second.x, is_new, static_cast<float>(to.left - RowRect(i).left));
      move(it->second.width, is_new, static_cast<float>(to.right - to.left));
    }
  }
  for (size_t i = 0; i < nav_.size(); ++i) {
    if (nav_[i].on) move(nav_y_, nav_y_.target() == 0, static_cast<float>(NavRect(i).top));
  }
}

bool Panel::Step(float seconds) {
  bool moving = false;
  const auto spring = [&](Spring& s, SpringSpec spec) {
    s.Step(seconds, spec);
    moving |= s.moving();
  };
  const auto fade = [&](Fade& f) {
    f.Step(seconds);
    moving |= f.moving();
  };
  spring(shown_scroll_, kGlide);
  spring(nav_y_, kGlide);
  fade(entered_);
  for (auto& [key, f] : hovers_) fade(f);
  std::erase_if(hovers_, [](const auto& h) { return !h.second.moving() && h.second.value() == 0; });
  for (auto& [action, f] : switches_) fade(f);
  for (auto& [action, f] : pictures_) fade(f);
  for (auto& [action, slide] : slides_) {
    spring(slide.x, kGlide);
    spring(slide.width, kGlide);
  }
  return moving;
}

void Panel::SnapMotion() {
  shown_scroll_.Snap(static_cast<float>(scroll_));
  entered_.Snap(true);
  hovers_.clear();
  if (KeyOf(hover_) != 0) hovers_[KeyOf(hover_)].Snap(true);
  if (hover_.button != kNone) hovers_[KeyOf({hover_.row, 0, kNone, kNone})].Snap(true);
  AimMotion(true);
}

bool Panel::IsNavNarrow() const { return Width(area_) < S(kNavWidth + kMinContent); }

int Panel::ContentWidth() const {
  return std::max(0, std::min(Width(area_) - NavWidth() - 2 * S(kSide), S(kMaxWidth)));
}

int Panel::HeightOf(size_t row) const {
  switch (rows_[row].kind) {
    case PanelRow::Kind::kSection:
      return S(kSection);
    case PanelRow::Kind::kNote:
      return S(kNote);
    default:
      return rows_[row].card ? S(kCard) + below_[row] * S(HasPictures(row) ? kPictures : kBelow)
                             : S(kItem);
  }
}

void Panel::Measure() {
  tops_.assign(1, 0);
  tops_.reserve(rows_.size() + 1);
  widths_.assign(rows_.size(), {});
  below_.assign(rows_.size(), 0);
  spots_.assign(rows_.size(), {});
  for (size_t i = 0; i < rows_.size(); ++i) {
    int total = 0;
    for (const PanelButton& button : rows_[i].buttons) {
      const auto [known, fresh] = text_widths_.try_emplace(button.text, 0);
      if (fresh) {
        known->second = static_cast<int>(painter_.Line(button.text, TextStyle::kBody, dpi_).width) +
                        2 * S(kButtonPad);
      }
      widths_[i].push_back(known->second);
      total += known->second;
    }
    const bool below = rows_[i].card && rows_[i].choices && !HasPictures(i) &&
                       (rows_[i].buttons.size() > 3 || total > ContentWidth() / 2);
    if (below) {
      const int lead = S(kPad) + (rows_[i].glyph.empty() ? 0 : S(kTile) + S(kPad)) + S(2);
      const int room = ContentWidth() - lead - S(kPad);
      int x = 0;
      int line = 0;
      for (const int width : widths_[i]) {
        if (x > 0 && x + width > room) {
          x = 0;
          ++line;
        }
        spots_[i].push_back({x, line});
        x += width;
      }
      below_[i] = line + 1;
    }
    if (HasPictures(i)) {
      const size_t columns = PictureColumns(i);
      below_[i] = static_cast<int>((rows_[i].buttons.size() + columns - 1) / columns);
    }
    tops_.push_back(tops_.back() + HeightOf(i));
  }
}

int Panel::ViewTop() const { return static_cast<int>(area_.top) + S(kHeader); }

int Panel::MaxScroll() const {
  const int content = (tops_.empty() ? 0 : tops_.back()) + S(kBottom);
  return std::max(0, content - (static_cast<int>(area_.bottom) - ViewTop()));
}

void Panel::SetScroll(int scroll) {
  scroll_ = std::clamp(scroll, 0, MaxScroll());
  shown_scroll_.GoTo(static_cast<float>(scroll_));
}

void Panel::Changed() const {
  if (callbacks_.on_changed) callbacks_.on_changed();
}

RECT Panel::RowRect(size_t index) const {
  const int width = ContentWidth();
  const int start = static_cast<int>(area_.left) + NavWidth();
  const int left = start + (static_cast<int>(area_.right) - start - width) / 2;
  const int top = ViewTop() + tops_[index] - scroll_ + shift_;
  return {left, top, left + width, ViewTop() + tops_[index + 1] - scroll_ + shift_};
}

int Panel::TextLeft(size_t row) const {
  const int left = static_cast<int>(RowRect(row).left) + S(kPad);
  return rows_[row].glyph.empty() ? left : left + S(kTile) + S(kPad);
}

RECT Panel::NavRect(size_t index) const {
  const bool narrow = IsNavNarrow();
  int top = static_cast<int>(area_.top) + S(narrow ? 24 : kNavTop);
  for (size_t i = 0; i <= index; ++i) {
    if (nav_[i].apart) top += S(kNavApart);
    if (i < index) top += S(kNavRow) + S(2);
  }
  const int side = S(narrow ? 8 : kNavSide);
  return {area_.left + side, top, area_.left + NavWidth() - side, top + S(kNavRow)};
}

RECT Panel::SearchRect() const {
  if (NavWidth() > 0 && !IsNavNarrow()) {
    const int top = static_cast<int>(area_.top) + S(62);
    return {area_.left + S(kNavSide), top, area_.left + NavWidth() - S(kNavSide), top + S(32)};
  }
  const int width = ContentWidth();
  const int start = static_cast<int>(area_.left) + NavWidth();
  const int right = start + (static_cast<int>(area_.right) - start + width) / 2;
  const int middle = static_cast<int>(area_.top) + S(48);
  return {right - S(kSearchWidth), middle - S(kSearchHeight) / 2, right,
          middle + S(kSearchHeight) / 2};
}

RECT Panel::ButtonRect(size_t row, size_t button) const {
  const RECT r = RowRect(row);
  if (HasPictures(row)) {
    const int step = S(kPictureWidth) + S(kPictureGap);
    const size_t columns = PictureColumns(row);
    const int from = TextLeft(row) + static_cast<int>(button % columns) * step;
    const int under = static_cast<int>(r.top) + S(kCard) + S(4) +
                      static_cast<int>(button / columns) * S(kPictures);
    return {from, under, from + S(kPictureWidth), under + S(kPictureHeight) + S(kPictureText)};
  }
  const int gap = rows_[row].choices ? 0 : S(4);
  int left = 0;
  int middle = 0;
  if (below_[row] > 0) {
    const POINT spot = spots_[row][button];
    left = TextLeft(row) + S(2) + static_cast<int>(spot.x);
    middle = static_cast<int>(r.bottom) - S(5) -
             S(kBelow) * (below_[row] - static_cast<int>(spot.y)) + S(kBelow) / 2;
  } else {
    int right = static_cast<int>(r.right) - S(kPad);
    for (size_t i = rows_[row].buttons.size(); i-- > button + 1;) right -= widths_[row][i] + gap;
    left = right - widths_[row][button];
    middle = static_cast<int>(r.top + r.bottom) / 2;
    if (rows_[row].kind == PanelRow::Kind::kSection) middle += S(3);  // beside its text
  }
  return {left, middle - S(kButtonHeight) / 2, left + widths_[row][button],
          middle + S(kButtonHeight) / 2};
}

size_t Panel::RowAt(int y) const {
  if (rows_.empty()) return 0;
  const int content = y - ViewTop() + scroll_;
  const auto it = std::upper_bound(tops_.begin() + 1, tops_.end(), content);
  return static_cast<size_t>(it - (tops_.begin() + 1));
}

Panel::Hit Panel::HitTest(POINT point) const {
  if (!Contains(point)) return {};
  if (point.x < area_.left + NavWidth()) {
    for (size_t i = 0; i < nav_.size(); ++i) {
      const RECT rect = NavRect(i);
      if (PtInRect(&rect, point)) return {kNone, nav_[i].action, kNone, i};
    }
    return {};
  }
  if (point.y < ViewTop()) return {};
  const size_t index = RowAt(static_cast<int>(point.y));
  if (index >= rows_.size()) return {};
  const RECT rect = RowRect(index);
  if (!PtInRect(&rect, point)) return {};
  for (size_t i = 0; i < rows_[index].buttons.size(); ++i) {
    const RECT button = ButtonRect(index, i);
    if (PtInRect(&button, point)) return {index, rows_[index].buttons[i].action, i, kNone};
  }
  return {index, rows_[index].action, kNone, kNone};
}

void Panel::OnMouseMove(POINT point) {
  const Hit hit = HitTest(point);
  if (hit == hover_) return;
  SetHover(hit);
  Changed();
}

void Panel::OnMouseLeave() {
  if (hover_ == Hit{}) return;
  SetHover({});
  Changed();
}

bool Panel::OnClick(POINT point) {
  const Hit hit = HitTest(point);
  if (hit.action == 0) return false;
  selected_ = IsSelectable(hit.row) ? hit.row : kNone;
  selected_button_ = hit.button;
  if (callbacks_.on_action) callbacks_.on_action(hit.row, hit.action);
  return true;
}

bool Panel::OnWheel(int delta) {
  const int before = scroll_;
  SetScroll(scroll_ - delta * S(kWheelStep) / WHEEL_DELTA);
  if (scroll_ == before) return false;
  SetHover({});
  Changed();
  return true;
}

bool Panel::IsSelectable(size_t row) const {
  return row < rows_.size() && (rows_[row].action != 0 || !rows_[row].buttons.empty());
}

void Panel::Select(size_t row) {
  selected_ = row;
  selected_button_ = rows_[row].action != 0 ? kNone : 0;
  const int view = static_cast<int>(area_.bottom) - ViewTop();
  if (tops_[row] < scroll_) SetScroll(tops_[row]);
  if (tops_[row + 1] > scroll_ + view) SetScroll(tops_[row + 1] - view);
  Changed();
  if (callbacks_.on_focus) callbacks_.on_focus();
}

void Panel::MoveSelection(int step) {
  const int count = static_cast<int>(rows_.size());
  int index = selected_ == kNone ? (step > 0 ? -1 : count) : static_cast<int>(selected_);
  for (int left = step > 0 ? step : -step; left > 0; --left) {
    int next = index;
    do {
      next += step > 0 ? 1 : -1;
    } while (next >= 0 && next < count && !IsSelectable(static_cast<size_t>(next)));
    if (next < 0 || next >= count) break;
    index = next;
  }
  if (index >= 0 && index < count && IsSelectable(static_cast<size_t>(index))) {
    Select(static_cast<size_t>(index));
  }
}

void Panel::MoveButton(int step) {
  if (selected_ == kNone) {
    // Between the categories, when no row has the keys.
    const auto it = std::ranges::find_if(nav_, &PanelNav::on);
    if (it == nav_.end() || !callbacks_.on_action) return;
    const auto at = static_cast<int>(it - nav_.begin()) + step;
    if (at < 0 || at >= static_cast<int>(nav_.size())) return;
    callbacks_.on_action(kNoRow, nav_[static_cast<size_t>(at)].action);
    return;
  }
  const PanelRow& row = rows_[selected_];
  // The row itself comes before its buttons, when it does something.
  const int first = row.action != 0 ? -1 : 0;
  const int last = static_cast<int>(row.buttons.size()) - 1;
  const int now = selected_button_ == kNone ? -1 : static_cast<int>(selected_button_);
  const int next = std::clamp(now + step, first, std::max(first, last));
  selected_button_ = next < 0 ? kNone : static_cast<size_t>(next);
  Changed();
  if (callbacks_.on_focus) callbacks_.on_focus();
}

void Panel::Activate() {
  if (selected_ == kNone || !callbacks_.on_action) return;
  const PanelRow& row = rows_[selected_];
  const int action =
      selected_button_ < row.buttons.size() ? row.buttons[selected_button_].action : row.action;
  if (action != 0) callbacks_.on_action(selected_, action);
}

namespace {

// Kinds of the parts a screen reader sees; a button of a row is kButton plus its place.
enum AccessibleKind { kTitlePart = 100, kNavPart, kRowPart, kButtonPart = 200 };

}  // namespace

std::vector<AccessibleItem> Panel::AccessibleItems() const {
  using Role = AccessibleRole;
  std::vector<AccessibleItem> out;
  if (rows_.empty() && title_.empty()) return out;
  out.push_back({.kind = kTitlePart,
                 .which = 0,
                 .role = Role::kHeading,
                 .name = title_,
                 .help = {},
                 .rect = {area_.left + NavWidth(), area_.top, area_.right, ViewTop()}});
  for (size_t i = 0; i < nav_.size(); ++i) {
    out.push_back({.kind = kNavPart,
                   .which = static_cast<int>(i),
                   .role = Role::kTabItem,
                   .name = nav_[i].text,
                   .help = {},
                   .rect = NavRect(i),
                   .selected = nav_[i].on});
  }
  for (size_t i = 0; i < rows_.size(); ++i) {
    const PanelRow& row = rows_[i];
    if (row.text.empty() && row.buttons.empty()) continue;  // only room
    const RECT rect = RowRect(i);
    const bool hidden = rect.bottom <= ViewTop() || rect.top >= area_.bottom;
    AccessibleItem item{.kind = kRowPart,
                        .which = static_cast<int>(i),
                        .role = Role::kText,
                        .name = row.text,
                        .help = row.detail,
                        .rect = rect,
                        .on = row.on,
                        .offscreen = hidden};
    if (row.kind == PanelRow::Kind::kSection) {
      item.role = Role::kHeading;
    } else if (row.kind == PanelRow::Kind::kItem && row.has_switch) {
      item.role = Role::kSwitch;
    } else if (row.kind == PanelRow::Kind::kItem && row.action != 0) {
      item.role = Role::kListItem;
    }
    out.push_back(std::move(item));
    for (size_t b = 0; b < row.buttons.size(); ++b) {
      const PanelButton& button = row.buttons[b];
      out.push_back({.kind = kButtonPart + static_cast<int>(b),
                     .which = static_cast<int>(i),
                     .role = row.choices ? Role::kTabItem : Role::kButton,
                     .name = button.text,
                     .help = row.text,
                     .rect = ButtonRect(i, b),
                     .selected = button.on,
                     .offscreen = hidden});
    }
  }
  return out;
}

void Panel::Invoke(const AccessibleItem& item) {
  if (!callbacks_.on_action) return;
  const auto which = static_cast<size_t>(item.which);
  if (item.kind == kNavPart && which < nav_.size()) {
    callbacks_.on_action(kNoRow, nav_[which].action);
    return;
  }
  if (which >= rows_.size()) return;
  const PanelRow& row = rows_[which];
  const auto button = static_cast<size_t>(item.kind - kButtonPart);
  const int action = item.kind == kRowPart ? row.action
                     : item.kind >= kButtonPart && button < row.buttons.size()
                         ? row.buttons[button].action
                         : 0;
  if (action == 0) return;
  selected_ = IsSelectable(which) ? which : kNone;
  selected_button_ = item.kind == kRowPart ? kNone : button;
  Changed();  // the keys are on it now
  callbacks_.on_action(which, action);
}

std::optional<AccessibleItem> Panel::FocusedItem() const {
  if (selected_ >= rows_.size()) return std::nullopt;
  AccessibleItem item;
  item.which = static_cast<int>(selected_);
  item.kind = selected_button_ < rows_[selected_].buttons.size()
                  ? kButtonPart + static_cast<int>(selected_button_)
                  : kRowPart;
  return item;
}

bool Panel::OnKey(UINT key) {
  switch (key) {
    case VK_DOWN:
      MoveSelection(1);
      return true;
    case VK_UP:
      MoveSelection(-1);
      return true;
    case VK_NEXT:
      MoveSelection(10);
      return true;
    case VK_PRIOR:
      MoveSelection(-10);
      return true;
    case VK_LEFT:
      MoveButton(-1);
      return true;
    case VK_RIGHT:
      MoveButton(1);
      return true;
    case VK_SPACE:
      if (!query_.empty()) return false;  // it is typed
      Activate();
      return true;
    case VK_RETURN:
      Activate();
      return true;
    case VK_DELETE:
      if (selected_ != kNone && rows_[selected_].remove != 0 && callbacks_.on_action) {
        callbacks_.on_action(selected_, rows_[selected_].remove);
      }
      return true;
    default:
      return false;
  }
}

void Panel::SetQuery(std::wstring query) {
  if (query == query_) return;
  query_ = std::move(query);
  scroll_ = 0;
  selected_ = kNone;
  if (callbacks_.on_query) callbacks_.on_query(query_);
}

bool Panel::OnChar(wchar_t c) {
  if (search_.empty()) return false;
  if (c == L'\b') {
    if (!query_.empty()) {
      // A letter outside the first plane is two units.
      const bool pair = query_.size() > 1 && IS_LOW_SURROGATE(query_.back()) &&
                        IS_HIGH_SURROGATE(query_[query_.size() - 2]);
      SetQuery(query_.substr(0, query_.size() - (pair ? 2 : 1)));
    }
  } else if (c == 0x1B) {
    SetQuery({});
  } else if (c == L' ' && query_.empty()) {
    return true;  // nothing to look for yet
  } else if (c >= L' ' && c != 0x7F && query_.size() < kMaxQuery) {
    SetQuery(query_ + c);
  }
  return true;
}

void Panel::PaintButtons(Painter& painter, const Theme& theme, size_t index) const {
  const PanelRow& row = rows_[index];
  if (row.buttons.empty()) return;
  const auto lit = [&](size_t button) {
    return selected_ == index && selected_button_ == button ? 1.0f
                                                            : HoverOf({index, 0, button, kNone});
  };
  if (HasPictures(index)) {
    for (size_t i = 0; i < row.buttons.size(); ++i) {
      PaintPicture(painter, theme, row.buttons[i], ButtonRect(index, i), lit(i));
    }
    return;
  }
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  for (size_t i = 0; row.choices && i < row.buttons.size();) {
    // A frame for each line of them.
    size_t end = i;
    while (end + 1 < row.buttons.size() &&
           ButtonRect(index, end + 1).top == ButtonRect(index, i).top) {
      ++end;
    }
    RECT track = ButtonRect(index, i);
    track.right = ButtonRect(index, end).right;
    InflateRect(&track, S(2), S(2));
    const float round = radius + static_cast<float>(S(2));
    painter.FillRound(track, round, theme.surface);
    painter.StrokeRound(track, round, theme.divider);
    i = end + 1;
  }
  if (row.choices) {
    // What is chosen slides to its place.
    const RECT to = ChoiceRect(index);
    const auto it = slides_.find(row.buttons[0].action);
    if (it != slides_.end() && to.right > to.left) {
      const float left = static_cast<float>(RowRect(index).left) + it->second.x.value();
      painter.FillRoundF(left, static_cast<float>(to.top), left + it->second.width.value(),
                         static_cast<float>(to.bottom), radius, theme.selected);
    }
  }
  for (size_t i = 0; i < row.buttons.size(); ++i) {
    const PanelButton& button = row.buttons[i];
    const RECT rect = ButtonRect(index, i);
    const float hover = lit(i);
    if (!row.choices) painter.FillRound(rect, radius, theme.surface);
    if (hover > 0 && !button.on) painter.FillRound(rect, radius, Faded(theme.hover, hover));
    const bool quiet = row.choices && !button.on;
    painter.Text(button.text, rect, TextStyle::kBody, quiet ? theme.text_muted : theme.text,
                 TextAlign::kCenter);
  }
}

void Panel::PaintSwitch(Painter& painter, const Theme& theme, const RECT& track, float on) const {
  const float round = static_cast<float>(Height(track)) / 2;
  painter.FillRound(track, round, theme.surface);
  if (on < 1) painter.StrokeRound(track, round, Faded(theme.text_faint, 1 - on));
  if (on > 0) painter.FillRound(track, round, Faded(theme.text, on));
  const auto gap = static_cast<float>(S(3));
  const float knob = static_cast<float>(Height(track)) - 2 * gap;
  const float way = static_cast<float>(Width(track)) - 2 * gap - knob;
  const float x = static_cast<float>(track.left) + gap + way * on;
  const float y = static_cast<float>(track.top) + gap;
  painter.FillRoundF(x, y, x + knob, y + knob, knob / 2, Faded(theme.text_muted, 1 - on));
  painter.FillRoundF(x, y, x + knob, y + knob, knob / 2, Faded(Color(theme.solid), on));
}

void Panel::PaintPicture(Painter& painter, const Theme& theme, const PanelButton& button,
                         const RECT& rect, float hover) const {
  const RECT frame{rect.left, rect.top, rect.right, rect.top + S(kPictureHeight)};
  const auto radius = static_cast<float>(S(metrics::kRadius));
  const bool light = button.picture == Picture::kThemeLight;
  const bool split = button.picture == Picture::kThemeSystem;
  const Color back = light                                   ? Color(RGB(246, 246, 246))
                     : split                                 ? Color(RGB(34, 34, 34))
                     : button.picture == Picture::kThemeDark ? Color(RGB(24, 24, 24))
                                                             : theme.hover;
  const Color ink = light                                            ? Color(0, 0, 0, 110)
                    : button.picture == Picture::kThemeDark || split ? Color(255, 255, 255, 110)
                                                                     : theme.text_muted;
  const Color sheet = light                                            ? Color(RGB(255, 255, 255))
                      : button.picture == Picture::kThemeDark || split ? Color(RGB(48, 48, 48))
                                                                       : theme.selected;
  painter.FillRound(frame, radius, back);

  // The column with its tabs, and the page.
  const bool right = button.picture == Picture::kColumnRight;
  const int width = button.picture == Picture::kNarrow ? S(16)
                    : button.picture == Picture::kWide ? S(38)
                                                       : S(26);
  const int inset = S(6);
  if (button.picture == Picture::kTabsTop) {
    // A bar with the tabs, and the page under it.
    const auto line = static_cast<float>(S(3));
    const auto y = static_cast<float>(frame.top + inset + S(3));
    for (int i = 0; i < 3; ++i) {
      const auto x = static_cast<float>(frame.left + inset + S(2) + i * S(22));
      painter.FillRoundF(x, y, x + static_cast<float>(S(17)), y + line, line / 2,
                         i == 0 ? ink : Faded(ink, 0.5f));
    }
    const RECT under{frame.left + inset, frame.top + inset + S(11), frame.right - inset,
                     frame.bottom - inset};
    painter.FillRound(under, static_cast<float>(S(5)), sheet);
  } else {
    RECT column{frame.left + inset, frame.top + inset, frame.left + inset + width,
                frame.bottom - inset};
    if (right) {
      column.right = frame.right - inset;
      column.left = column.right - width;
    }
    const auto line_height = static_cast<float>(S(3));
    for (int i = 0; i < 3; ++i) {
      const auto y = static_cast<float>(column.top + S(4) + i * S(8));
      const auto end = static_cast<float>(column.right - S(i == 1 ? 8 : 4));
      painter.FillRoundF(static_cast<float>(column.left + S(2)), y, end, y + line_height,
                         line_height / 2, i == 0 ? ink : Faded(ink, 0.5f));
    }
    const bool edge = button.picture == Picture::kEdgeToEdge;
    const int gap = edge ? 0 : inset;
    RECT page{column.right + S(3), frame.top + gap, frame.right - gap, frame.bottom - gap};
    if (right) {
      page.left = frame.left + gap;
      page.right = column.left - S(3);
    }
    if (edge) {
      // Only the corners on the outside are round.
      const RECT longer{page.left - 2 * S(metrics::kRadius), page.top, page.right, page.bottom};
      painter.PushClip(page);
      painter.FillRound(longer, radius, sheet);
      painter.PopClip();
    } else {
      painter.FillRound(page, static_cast<float>(S(5)), sheet);
    }
    if (split) {
      const RECT half{(frame.left + frame.right) / 2, frame.top, frame.right, frame.bottom};
      painter.PushClip(half);
      painter.FillRound(frame, radius, Color(RGB(246, 246, 246)));
      painter.FillRound(page, static_cast<float>(S(5)), Color(RGB(255, 255, 255)));
      painter.PopClip();
    }
  }

  const auto it = pictures_.find(button.action);
  const float on = it == pictures_.end() ? (button.on ? 1.0f : 0.0f) : it->second.value();
  painter.StrokeRound(frame, radius, theme.divider);
  if (hover > 0 && on < 1)
    painter.StrokeRound(frame, radius, Faded(theme.text_muted, hover * (1 - on)));
  if (on > 0) {
    painter.StrokeRound(frame, radius, Faded(theme.text, on), static_cast<float>(S(2)));
  }
  const RECT text{rect.left, frame.bottom + S(4), rect.right, rect.bottom};
  painter.Text(button.text, text, button.on ? TextStyle::kStrong : TextStyle::kSmall,
               button.on ? theme.text : theme.text_muted, TextAlign::kCenter);
}

void Panel::PaintRow(Painter& painter, const Theme& theme, size_t index) const {
  const PanelRow& row = rows_[index];
  const RECT rect = RowRect(index);
  if (row.kind == PanelRow::Kind::kSection) {
    const bool over_card = index + 1 < rows_.size() && rows_[index + 1].card;
    const bool does = !row.buttons.empty();
    const LONG end = does ? ButtonRect(index, 0).left - S(kPad) : rect.right;
    const RECT text{rect.left + (over_card ? S(4) : 0), rect.top + S(does ? 6 : 14), end,
                    rect.bottom};
    painter.Text(row.text, text,
                 does        ? TextStyle::kStrong
                 : over_card ? TextStyle::kSmall
                             : TextStyle::kBody,
                 does ? theme.text : theme.text_muted, TextAlign::kLeft);
    PaintButtons(painter, theme, index);
    return;
  }
  if (row.kind == PanelRow::Kind::kNote) {
    painter.Text(row.text, rect, TextStyle::kBody, theme.text_faint, TextAlign::kLeft);
    return;
  }
  const bool does = row.action != 0 || (!row.buttons.empty() && !row.card);
  RECT back = rect;
  if (row.card) InflateRect(&back, -S(3), -S(3));
  const float radius = static_cast<float>(S(metrics::kButtonRadius));
  const float lit = does ? HoverOf({index, 0, kNone, kNone}) : 0.0f;
  if (index == selected_) {
    painter.FillRound(back, radius, theme.hover);
  } else if (lit > 0) {
    painter.FillRound(back, radius, Faded(theme.hover, lit));
  }
  // The line between two rows of a card.
  if (row.card && index > 0 && rows_[index - 1].card) {
    painter.Fill({rect.left + S(kPad), rect.top, rect.right - S(kPad), rect.top + 1},
                 theme.divider);
  }

  const int first =
      row.card ? static_cast<int>(rect.top) + S(kCard) : static_cast<int>(rect.bottom);
  const int middle = (static_cast<int>(rect.top) + first) / 2;
  int left = static_cast<int>(rect.left) + S(kPad);
  int right = static_cast<int>(rect.right) - S(kPad);
  if (!row.glyph.empty()) {
    const RECT tile{left, middle - S(kTile) / 2, left + S(kTile), middle + S(kTile) / 2};
    painter.FillRound(tile, radius, theme.surface);
    painter.Text(row.glyph, tile, TextStyle::kGlyph, theme.text_muted, TextAlign::kCenter);
    left = TextLeft(index);
  } else if (!row.icon_url.empty()) {
    const int size = S(metrics::kIcon);
    const RECT icon{left, middle - size / 2, left + size, middle - size / 2 + size};
    if (const IconImage* image = icons_.Get(row.icon_url, size)) {
      painter.Image(image->pixels.data(), image->size, icon);
    } else {
      const std::wstring host = DisplayHost(row.icon_url);
      const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
      const IconImage& tile = icons_.Tile(theme.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
      painter.Image(tile.pixels.data(), tile.size, icon, 0.09f);
      painter.Text(std::wstring_view(&letter, 1), icon, TextStyle::kTile, theme.text_muted,
                   TextAlign::kCenter);
    }
    left += size + S(kPad);
  }
  PaintButtons(painter, theme, index);
  if (!row.buttons.empty() && below_[index] == 0 && !HasPictures(index)) {
    right = static_cast<int>(ButtonRect(index, 0).left) - S(kPad);
  }
  if (row.has_switch) {
    const RECT track{right - S(kSwitchWidth), middle - S(kSwitchHeight) / 2, right,
                     middle + S(kSwitchHeight) / 2};
    const auto it = switches_.find(row.action);
    PaintSwitch(painter, theme, track,
                it == switches_.end() ? (row.on ? 1.0f : 0.0f) : it->second.value());
    right = static_cast<int>(track.left) - S(kPad);
  }
  if (right > left && row.card) {
    const bool two = !row.detail.empty();
    const RECT text{left, rect.top + (two ? S(10) : 0), right, two ? middle + S(1) : first};
    painter.Text(row.text, text, TextStyle::kStrong, theme.text, TextAlign::kLeft);
    if (two) {
      painter.Text(row.detail, {left, middle + S(1), right, first - S(9)}, TextStyle::kSmall,
                   theme.text_muted, TextAlign::kLeft);
    }
  } else if (right > left) {
    // The text takes what it needs, up to two thirds, and the detail the rest.
    const int space = right - left;
    int width = space;
    if (!row.detail.empty()) {
      const int wanted =
          static_cast<int>(painter_.Line(row.text, TextStyle::kBody, dpi_).width) + S(2);
      width = std::min(wanted, space * 2 / 3);
      const RECT detail{left + width + S(kPad), rect.top, right, rect.bottom};
      if (detail.right > detail.left) {
        painter.Text(row.detail, detail, TextStyle::kBody, theme.text_muted, TextAlign::kLeft);
      }
    }
    const RECT text{left, rect.top, left + width, rect.bottom};
    painter.Text(row.text, text, TextStyle::kBody, theme.text, TextAlign::kLeft);
  }
  if (row.progress >= 0) {
    const float y = static_cast<float>(rect.bottom - S(5));
    const float start = static_cast<float>(rect.left + S(kPad));
    const float end = static_cast<float>(rect.right - S(kPad));
    const float thick = static_cast<float>(S(2));
    painter.FillRoundF(start, y, end, y + thick, thick / 2, theme.surface);
    painter.FillRoundF(start, y, start + (end - start) * std::min(row.progress, 1.0f), y + thick,
                       thick / 2, theme.text);
  }
}

void Panel::PaintSearch(Painter& painter, const Theme& theme) const {
  if (search_.empty()) return;
  const bool beside = NavWidth() > 0 && !IsNavNarrow();
  if (!beside && ContentWidth() <= S(kSearchWidth) * 3 / 2) return;
  const RECT box = SearchRect();
  painter.FillRound(box, static_cast<float>(S(metrics::kRadius)), theme.surface);
  const int icon = static_cast<int>(box.left) + S(8) + S(18);
  painter.Text(kGlyphSearch, {box.left + S(8), box.top, icon, box.bottom}, TextStyle::kIcon,
               theme.text_faint, TextAlign::kCenter);
  painter.Text(query_.empty() ? search_ : query_ + L"|",
               {icon + S(4), box.top, box.right - S(8), box.bottom}, TextStyle::kBody,
               query_.empty() ? theme.text_faint : theme.text, TextAlign::kLeft);
}

void Panel::PaintNav(Painter& painter, const Theme& theme) const {
  if (NavWidth() == 0) return;
  const RECT whole{area_.left, area_.top, area_.left + NavWidth(), area_.bottom};
  // Round at the left only.
  painter.PushClip(whole);
  painter.FillRound({whole.left, whole.top, whole.right + S(40), whole.bottom}, corners_,
                    theme.surface);
  painter.PopClip();
  painter.Fill({whole.right - 1, whole.top, whole.right, whole.bottom}, theme.divider);
  const bool narrow = IsNavNarrow();
  if (!narrow) {
    painter.Text(nav_title_,
                 {whole.left + S(kNavSide + 8), whole.top + S(22), whole.right, whole.top + S(54)},
                 TextStyle::kStrong, theme.text, TextAlign::kLeft);
  }
  for (size_t i = 0; i < nav_.size(); ++i) {
    if (!nav_[i].on) continue;
    RECT rect = NavRect(i);
    const auto top = static_cast<float>(nav_y_.value());
    painter.FillRoundF(static_cast<float>(rect.left), top, static_cast<float>(rect.right),
                       top + static_cast<float>(Height(rect)),
                       static_cast<float>(S(metrics::kButtonRadius)), theme.selected);
  }
  for (size_t i = 0; i < nav_.size(); ++i) {
    const RECT rect = NavRect(i);
    if (nav_[i].apart) {
      const int y = static_cast<int>(rect.top) - S(kNavApart) / 2 - S(1);
      painter.Fill({rect.left + S(8), y, rect.right - S(8), y + 1}, theme.divider);
    }
    const float lit = HoverOf({kNone, 0, kNone, i});
    if (lit > 0 && !nav_[i].on) {
      painter.FillRound(rect, static_cast<float>(S(metrics::kButtonRadius)),
                        Faded(theme.hover, lit));
    }
    const Color color = nav_[i].on || hover_.nav == i ? theme.text : theme.text_muted;
    if (narrow) {
      painter.Text(nav_[i].glyph, rect, TextStyle::kGlyph, color, TextAlign::kCenter);
      continue;
    }
    const int icon = static_cast<int>(rect.left) + S(8) + S(18);
    painter.Text(nav_[i].glyph, {rect.left + S(8), rect.top, icon, rect.bottom}, TextStyle::kGlyph,
                 color, TextAlign::kCenter);
    painter.Text(nav_[i].text, {icon + S(10), rect.top, rect.right - S(4), rect.bottom},
                 nav_[i].on ? TextStyle::kStrong : TextStyle::kBody, color, TextAlign::kLeft);
  }
}

void Panel::Paint(Painter& painter, const Theme& theme) const {
  const int width = ContentWidth();
  if (width <= 2 * S(kSide)) return;
  PaintNav(painter, theme);
  const int start = static_cast<int>(area_.left) + NavWidth();
  int left = start + (static_cast<int>(area_.right) - start - width) / 2;
  const RECT title{left, area_.top + S(26), left + width, area_.top + S(70)};
  if (!glyph_.empty()) {
    painter.Text(glyph_, {left, title.top, left + S(24), title.bottom}, TextStyle::kGlyph,
                 theme.text, TextAlign::kCenter);
    left += S(34);
  }
  const bool no_search = (NavWidth() == 0 || IsNavNarrow()) && width <= S(kSearchWidth) * 3 / 2;
  painter.Text(no_search && !query_.empty() ? query_ : title_,
               {left, title.top, title.right, title.bottom}, TextStyle::kTitle, theme.text,
               TextAlign::kLeft);
  PaintSearch(painter, theme);
  painter.PushClip({start, ViewTop(), area_.right, area_.bottom});
  const float in = entered_.value();
  shift_ = scroll_ - static_cast<int>(std::lround(shown_scroll_.value())) +
           static_cast<int>(std::lround(static_cast<float>(S(kEnter)) * (1 - in)));
  const size_t from = RowAt(ViewTop() - shift_);
  // The frames first, whole even where only a part is in sight.
  size_t group = from;
  while (group > 0 && group < rows_.size() && rows_[group].card && rows_[group - 1].card) --group;
  for (size_t i = group; i < rows_.size() && RowRect(i).top < area_.bottom;) {
    if (!rows_[i].card) {
      ++i;
      continue;
    }
    size_t end = i;
    while (end + 1 < rows_.size() && rows_[end + 1].card) ++end;
    const RECT top = RowRect(i);
    const RECT frame{top.left, top.top, top.right, RowRect(end).bottom};
    const auto radius = static_cast<float>(S(metrics::kRadius));
    painter.FillRound(frame, radius, theme.surface);
    painter.StrokeRound(frame, radius, theme.divider);
    i = end + 1;
  }
  for (size_t i = from; i < rows_.size(); ++i) {
    if (RowRect(i).top >= area_.bottom) break;
    PaintRow(painter, theme, i);
  }
  shift_ = 0;
  // Comes out of the page's own colour.
  if (in < 1) {
    // The clip cuts what is above and to the left.
    painter.FillRound({start - S(40), ViewTop() - S(40), area_.right, area_.bottom}, corners_,
                      Faded(Color(theme.solid), 1 - in));
  }
  painter.PopClip();
}

}  // namespace sill
