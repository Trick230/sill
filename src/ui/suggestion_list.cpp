#include "ui/suggestion_list.h"

#include <algorithm>
#include <cwctype>
#include <utility>

#include "core/url_input.h"

namespace sill {
namespace {

// Device-independent pixels.
constexpr int kRow = 38;
constexpr int kRowInColumn = 34;
constexpr int kInset = 4;

}  // namespace

void SuggestionList::Set(std::vector<Suggestion> items) {
  items_ = std::move(items);
  hover_ = kNone;
  selected_ = kNone;
  fades_.Clear();
}

void SuggestionList::SetLayout(const RECT& field, int bottom, UINT dpi, bool in_column) {
  field_ = field;
  bottom_ = bottom;
  dpi_ = dpi;
  in_column_ = in_column;
}

size_t SuggestionList::RowCount() const {
  const int top = static_cast<int>(field_.bottom) + S(metrics::kGap) + S(kInset);
  const int room = bottom_ - S(metrics::kGap) - S(kInset) - top;
  const int rows = room / S(in_column_ ? kRowInColumn : kRow);
  return std::min({items_.size(), kMaxRows, static_cast<size_t>(std::max(rows, 0))});
}

RECT SuggestionList::RowRect(size_t index) const {
  const int height = S(in_column_ ? kRowInColumn : kRow);
  const int top = static_cast<int>(field_.bottom) + S(metrics::kGap) + S(kInset) +
                  static_cast<int>(index) * height;
  return {field_.left + S(kInset), top, field_.right - S(kInset), top + height};
}

RECT SuggestionList::Box() const {
  const RECT first = RowRect(0);
  const RECT last = RowRect(RowCount() - 1);
  return {field_.left, first.top - S(kInset), field_.right, last.bottom + S(kInset)};
}

bool SuggestionList::Contains(POINT point) const {
  if (!visible()) return false;
  const RECT box = Box();
  return PtInRect(&box, point) != FALSE;
}

size_t SuggestionList::RowAt(POINT point) const {
  for (size_t i = 0; i < RowCount(); ++i) {
    const RECT row = RowRect(i);
    if (PtInRect(&row, point)) return i;
  }
  return kNone;
}

bool SuggestionList::OnMouseMove(POINT point, bool motion) {
  const size_t row = visible() ? RowAt(point) : kNone;
  if (row == hover_) return false;
  hover_ = row;
  fades_.Aim(row == kNone ? 0 : row + 1, motion);
  return true;
}

bool SuggestionList::Move(int step) {
  if (!visible()) return false;
  // One place more than the rows, for none of them.
  const int places = static_cast<int>(RowCount()) + 1;
  const int now = selected_ == kNone ? 0 : static_cast<int>(selected_) + 1;
  const int next = ((now + step) % places + places) % places;
  selected_ = next == 0 ? kNone : static_cast<size_t>(next - 1);
  return true;
}

std::optional<std::wstring> SuggestionList::At(POINT point) const {
  const size_t row = visible() ? RowAt(point) : kNone;
  return row == kNone ? std::nullopt : std::optional(items_[row].url);
}

std::optional<std::wstring> SuggestionList::Selected() const {
  if (!visible() || selected_ >= RowCount()) return std::nullopt;
  return items_[selected_].url;
}

std::wstring SuggestionList::SelectedSaid() const {
  if (!visible() || selected_ >= RowCount()) return {};
  const Suggestion& one = items_[selected_];
  return one.title.empty() || one.title == one.url ? one.url : one.title + L", " + one.url;
}

void SuggestionList::Paint(Painter& painter, const Theme& theme) const {
  if (!visible()) return;
  const RECT box = Box();
  const auto radius = static_cast<float>(S(metrics::kRadius));
  painter.FillRound(box, radius, Color(theme.field));
  painter.StrokeRound(box, radius, Color(theme.field_border));
  for (size_t i = 0; i < RowCount(); ++i) {
    const Suggestion& item = items_[i];
    const RECT row = RowRect(i);
    const auto round = static_cast<float>(S(metrics::kButtonRadius));
    if (i == selected_) {
      painter.FillRound(row, round, theme.selected);
    } else if (const float lit = fades_.Of(i + 1); lit > 0) {
      painter.FillRound(row, round, Faded(theme.hover, lit));
    }
    const int size = S(metrics::kIcon);
    const int left = static_cast<int>(row.left) + S(metrics::kRowLead - kInset);
    const int top = static_cast<int>(row.top) + (static_cast<int>(row.bottom - row.top) - size) / 2;
    const RECT icon{left, top, left + size, top + size};
    const std::wstring host = DisplayHost(item.url);
    if (const IconImage* image = icons_.Get(item.url, size)) {
      painter.Image(image->pixels.data(), image->size, icon);
    } else {
      const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
      const IconImage& tile = icons_.Tile(theme.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
      painter.Image(tile.pixels.data(), tile.size, icon, 0.09f);
      painter.Text(std::wstring_view(&letter, 1), icon, TextStyle::kTile, theme.text_muted,
                   TextAlign::kCenter);
    }
    const int start = left + size + S(metrics::kGap);
    const int end = static_cast<int>(row.right) - S(metrics::kGap);
    const std::wstring& title = item.title.empty() ? host : item.title;
    // In the column there is room for the title only.
    const int split = in_column_ || item.title.empty() ? end : start + (end - start) * 2 / 3;
    painter.Text(title, {start, row.top, split, row.bottom}, TextStyle::kBody, theme.text,
                 TextAlign::kLeft);
    if (split < end) {
      painter.Text(host, {split + S(metrics::kGap), row.top, end, row.bottom}, TextStyle::kBody,
                   theme.text_muted, TextAlign::kLeft);
    }
  }
}

}  // namespace sill
