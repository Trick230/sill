#include "ui/panel.h"

#include <algorithm>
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

int Width(const RECT& r) { return static_cast<int>(r.right - r.left); }
int Height(const RECT& r) { return static_cast<int>(r.bottom - r.top); }

}  // namespace

void Panel::Set(std::wstring title, bool searchable, std::vector<PanelRow> rows, bool fresh) {
  if (rows.size() != rows_.size()) selected_ = kNone;  // it would be on another one
  title_ = std::move(title);
  searchable_ = searchable;
  rows_ = std::move(rows);
  hover_ = {};
  if (fresh) {
    scroll_ = 0;
    selected_ = kNone;
    query_.clear();
  }
  if (selected_ != kNone && !IsSelectable(selected_)) selected_ = kNone;
  Measure();
  SetScroll(scroll_);
  Changed();
}

void Panel::Clear() {
  rows_ = {};
  tops_ = {};
  widths_ = {};
  hover_ = {};
  selected_ = kNone;
}

void Panel::SetLayout(const RECT& area, UINT dpi) {
  area_ = area;
  if (dpi != dpi_) {
    dpi_ = dpi;
    text_widths_.clear();
    Measure();
  }
  SetScroll(scroll_);
}

int Panel::HeightOf(const PanelRow& row) const {
  switch (row.kind) {
    case PanelRow::Kind::kSection:
      return S(kSection);
    case PanelRow::Kind::kNote:
      return S(kNote);
    default:
      return S(kItem);
  }
}

void Panel::Measure() {
  tops_.assign(1, 0);
  tops_.reserve(rows_.size() + 1);
  widths_.assign(rows_.size(), {});
  for (size_t i = 0; i < rows_.size(); ++i) {
    tops_.push_back(tops_.back() + HeightOf(rows_[i]));
    for (const PanelButton& button : rows_[i].buttons) {
      const auto [known, fresh] = text_widths_.try_emplace(button.text, 0);
      if (fresh) {
        known->second = static_cast<int>(painter_.Line(button.text, TextStyle::kBody, dpi_).width) +
                        2 * S(kButtonPad);
      }
      widths_[i].push_back(known->second);
    }
  }
}

int Panel::ViewTop() const { return static_cast<int>(area_.top) + S(kHeader); }

int Panel::MaxScroll() const {
  const int content = (tops_.empty() ? 0 : tops_.back()) + S(kBottom);
  return std::max(0, content - (static_cast<int>(area_.bottom) - ViewTop()));
}

void Panel::SetScroll(int scroll) { scroll_ = std::clamp(scroll, 0, MaxScroll()); }

void Panel::Changed() const {
  if (callbacks_.on_changed) callbacks_.on_changed();
}

RECT Panel::RowRect(size_t index) const {
  const int width = std::min(Width(area_) - 2 * S(kSide), S(kMaxWidth));
  const int left = static_cast<int>(area_.left) + (Width(area_) - width) / 2;
  const int top = ViewTop() + tops_[index] - scroll_;
  return {left, top, left + width, ViewTop() + tops_[index + 1] - scroll_};
}

RECT Panel::ButtonRect(size_t row, size_t button) const {
  RECT r = RowRect(row);
  int right = static_cast<int>(r.right) - S(kPad) / 2;
  for (size_t i = rows_[row].buttons.size(); i-- > button + 1;) right -= widths_[row][i] + S(4);
  const int middle = static_cast<int>(r.top + r.bottom) / 2;
  return {right - widths_[row][button], middle - S(kButtonHeight) / 2, right,
          middle + S(kButtonHeight) / 2};
}

size_t Panel::RowAt(int y) const {
  if (rows_.empty()) return 0;
  const int content = y - ViewTop() + scroll_;
  const auto it = std::upper_bound(tops_.begin() + 1, tops_.end(), content);
  return static_cast<size_t>(it - (tops_.begin() + 1));
}

Panel::Hit Panel::HitTest(POINT point) const {
  if (!Contains(point) || point.y < ViewTop()) return {};
  const size_t index = RowAt(static_cast<int>(point.y));
  if (index >= rows_.size()) return {};
  const RECT rect = RowRect(index);
  if (!PtInRect(&rect, point)) return {};
  for (size_t i = 0; i < rows_[index].buttons.size(); ++i) {
    const RECT button = ButtonRect(index, i);
    if (PtInRect(&button, point)) return {index, rows_[index].buttons[i].action, i};
  }
  return {index, rows_[index].action, kNone};
}

void Panel::OnMouseMove(POINT point) {
  const Hit hit = HitTest(point);
  if (hit == hover_) return;
  hover_ = hit;
  Changed();
}

void Panel::OnMouseLeave() {
  if (hover_ == Hit{}) return;
  hover_ = {};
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
  hover_ = {};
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
  if (selected_ == kNone) return;
  const PanelRow& row = rows_[selected_];
  // The row itself comes before its buttons, when it does something.
  const int first = row.action != 0 ? -1 : 0;
  const int last = static_cast<int>(row.buttons.size()) - 1;
  const int now = selected_button_ == kNone ? -1 : static_cast<int>(selected_button_);
  const int next = std::clamp(now + step, first, std::max(first, last));
  selected_button_ = next < 0 ? kNone : static_cast<size_t>(next);
  Changed();
}

void Panel::Activate() {
  if (selected_ == kNone || !callbacks_.on_action) return;
  const PanelRow& row = rows_[selected_];
  const int action =
      selected_button_ < row.buttons.size() ? row.buttons[selected_button_].action : row.action;
  if (action != 0) callbacks_.on_action(selected_, action);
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
      if (searchable_) return false;  // it is typed
      Activate();
      return true;
    case VK_RETURN:
      Activate();
      return true;
    case VK_DELETE:
      // The last button is the one that takes away.
      if (searchable_ && selected_ != kNone && !rows_[selected_].buttons.empty() &&
          callbacks_.on_action) {
        callbacks_.on_action(selected_, rows_[selected_].buttons.back().action);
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
  if (!searchable_) return false;
  if (c == L'\b') {
    if (!query_.empty()) {
      // A letter outside the first plane is two units.
      const bool pair = query_.size() > 1 && IS_LOW_SURROGATE(query_.back()) &&
                        IS_HIGH_SURROGATE(query_[query_.size() - 2]);
      SetQuery(query_.substr(0, query_.size() - (pair ? 2 : 1)));
    }
  } else if (c == 0x1B) {
    SetQuery({});
  } else if (c >= L' ' && c != 0x7F && query_.size() < kMaxQuery) {
    SetQuery(query_ + c);
  }
  return true;
}

void Panel::PaintRow(Painter& painter, const Theme& theme, size_t index) const {
  const PanelRow& row = rows_[index];
  const RECT rect = RowRect(index);
  if (row.kind == PanelRow::Kind::kSection) {
    const RECT text{rect.left, rect.top + S(14), rect.right, rect.bottom};
    painter.Text(row.text, text, TextStyle::kBody, theme.text_muted, TextAlign::kLeft);
    return;
  }
  if (row.kind == PanelRow::Kind::kNote) {
    painter.Text(row.text, rect, TextStyle::kBody, theme.text_faint, TextAlign::kLeft);
    return;
  }
  const bool hovered = hover_.row == index && (row.action != 0 || !row.buttons.empty());
  const float radius = static_cast<float>(S(metrics::kRadius));
  if (index == selected_) {
    painter.FillRound(rect, radius, theme.selected);
  } else if (hovered) {
    painter.FillRound(rect, radius, theme.hover);
  }

  int left = static_cast<int>(rect.left) + S(kPad);
  int right = static_cast<int>(rect.right) - S(kPad);
  if (!row.icon_url.empty()) {
    const int size = S(metrics::kIcon);
    const int top = static_cast<int>(rect.top) + (Height(rect) - size) / 2;
    const RECT icon{left, top, left + size, top + size};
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
  for (size_t i = row.buttons.size(); i-- > 0;) {
    const RECT button = ButtonRect(index, i);
    const bool lit = (hover_.row == index && hover_.button == i) ||
                     (selected_ == index && selected_button_ == i);
    painter.FillRound(button, static_cast<float>(S(metrics::kButtonRadius)),
                      lit ? theme.selected : theme.surface);
    painter.Text(row.buttons[i].text, button, TextStyle::kBody, theme.text, TextAlign::kCenter);
    right = static_cast<int>(button.left) - S(kPad);
  }
  if (row.has_switch) {
    const int middle = static_cast<int>(rect.top + rect.bottom) / 2;
    const RECT track{right - S(kSwitchWidth), middle - S(kSwitchHeight) / 2, right,
                     middle + S(kSwitchHeight) / 2};
    const float round = static_cast<float>(Height(track)) / 2;
    painter.FillRound(track, round, row.on ? theme.text : theme.surface);
    if (!row.on) painter.StrokeRound(track, round, theme.text_faint);
    const int gap = S(3);
    const int knob = Height(track) - 2 * gap;
    const int x =
        row.on ? static_cast<int>(track.right) - gap - knob : static_cast<int>(track.left) + gap;
    painter.FillRoundF(static_cast<float>(x), static_cast<float>(track.top + gap),
                       static_cast<float>(x + knob), static_cast<float>(track.top + gap + knob),
                       static_cast<float>(knob) / 2,
                       row.on ? Color(theme.solid) : theme.text_muted);
    right = static_cast<int>(track.left) - S(kPad);
  }
  if (right > left) {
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

void Panel::Paint(Painter& painter, const Theme& theme) const {
  if (Width(area_) <= 2 * S(kSide)) return;
  const int width = std::min(Width(area_) - 2 * S(kSide), S(kMaxWidth));
  const int left = static_cast<int>(area_.left) + (Width(area_) - width) / 2;
  const RECT title{left, area_.top + S(26), left + width, area_.top + S(70)};
  painter.Text(title_, title, TextStyle::kField, theme.text, TextAlign::kLeft);
  if (searchable_ && width > S(kSearchWidth) * 3 / 2) {
    const int middle = static_cast<int>(title.top + title.bottom) / 2;
    const RECT box{left + width - S(kSearchWidth), middle - S(kSearchHeight) / 2, left + width,
                   middle + S(kSearchHeight) / 2};
    painter.FillRound(box, static_cast<float>(S(metrics::kRadius)), theme.surface);
    const RECT text{box.left + S(kPad), box.top, box.right - S(kPad), box.bottom};
    painter.Text(query_.empty() ? std::wstring(L"Type to search") : query_ + L"|", text,
                 TextStyle::kBody, query_.empty() ? theme.text_faint : theme.text,
                 TextAlign::kLeft);
  }
  painter.PushClip({area_.left, ViewTop(), area_.right, area_.bottom});
  for (size_t i = RowAt(ViewTop()); i < rows_.size(); ++i) {
    if (RowRect(i).top >= area_.bottom) break;
    PaintRow(painter, theme, i);
  }
  painter.PopClip();
}

}  // namespace sill
