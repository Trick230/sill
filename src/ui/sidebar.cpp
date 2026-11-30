#include "ui/sidebar.h"

#include <algorithm>
#include <cwctype>

#include "core/url_input.h"

namespace sill {
namespace {

using Kind = SidebarHit::Kind;

constexpr wchar_t kGlyphMinimize[] = L"";
constexpr wchar_t kGlyphMaximize[] = L"";
constexpr wchar_t kGlyphRestore[] = L"";
constexpr wchar_t kGlyphClose[] = L"";
constexpr wchar_t kGlyphAdd[] = L"";
constexpr COLORREF kCloseHover = RGB(196, 43, 28);
constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr int kIconSize = 16;

bool Contains(const RECT& rect, POINT point) { return PtInRect(&rect, point) != FALSE; }

std::wstring RowTitle(const Tab& tab) {
  if (tab.IsBlank()) return L"New tab";
  return tab.title.empty() ? DisplayHost(tab.url) : tab.title;
}

// A quiet colour that is always the same for a host.
COLORREF TileColor(const std::wstring& host) {
  static constexpr COLORREF kColors[] = {RGB(92, 107, 192), RGB(38, 139, 130), RGB(171, 94, 63),
                                         RGB(126, 87, 162), RGB(69, 124, 72),  RGB(173, 79, 108),
                                         RGB(74, 120, 160), RGB(138, 116, 52)};
  size_t hash = 0;
  for (const wchar_t c : host) hash = hash * 31 + static_cast<size_t>(c);
  return kColors[hash % std::size(kColors)];
}

}  // namespace

void Sidebar::SetLayout(int height, UINT dpi) {
  height_ = height;
  dpi_ = dpi;
  scroll_ = std::clamp(scroll_, 0, MaxScroll());
}

bool Sidebar::ActiveIsBlank() const {
  const Tab* tab = model_.Find(model_.active_id());
  return !tab || tab->IsBlank();
}

RECT Sidebar::CaptionButtonRect(int from_right) const {
  const int w = Scale(metrics::kCaptionButtonWidth, dpi_);
  const int right = width() - Scale(5, dpi_) - from_right * w;
  return {right - w, Scale(4, dpi_), right, Scale(metrics::kCaptionHeight - 6, dpi_)};
}

RECT Sidebar::NewTabRect() const {
  const int left = Scale(metrics::kMargin, dpi_);
  return {left, Scale(4, dpi_), left + Scale(metrics::kCaptionButtonWidth, dpi_),
          Scale(metrics::kCaptionHeight - 6, dpi_)};
}

RECT Sidebar::AddressRect() const {
  const int top = Scale(metrics::kCaptionHeight, dpi_);
  const int margin = Scale(metrics::kMargin, dpi_);
  return {margin, top, width() - margin, top + Scale(metrics::kRowHeight, dpi_)};
}

RECT Sidebar::ListRect() const {
  const RECT above = AddressRect();
  return {above.left, above.bottom + Scale(metrics::kMargin, dpi_), above.right,
          height_ - Scale(metrics::kMargin, dpi_)};
}

int Sidebar::RowPitch() const { return Scale(metrics::kRowHeight + metrics::kRowGap, dpi_); }

int Sidebar::MaxScroll() const {
  const RECT list = ListRect();
  const int content = static_cast<int>(model_.tabs().size()) * RowPitch();
  return std::max(0, content - static_cast<int>(list.bottom - list.top));
}

RECT Sidebar::RowRect(size_t index) const {
  const RECT list = ListRect();
  const int top = static_cast<int>(list.top) + static_cast<int>(index) * RowPitch() - scroll_;
  return {list.left, top, list.right, top + Scale(metrics::kRowHeight, dpi_)};
}

RECT Sidebar::RowCloseRect(const RECT& row) const {
  return {row.right - Scale(30, dpi_), row.top, row.right, row.bottom};
}

SidebarHit Sidebar::HitTest(POINT point) const {
  if (point.x < 0 || point.x >= width() || point.y < 0) return {};
  if (Contains(CaptionButtonRect(0), point)) return {Kind::kClose, kNoTab};
  if (Contains(CaptionButtonRect(1), point)) return {Kind::kMaximize, kNoTab};
  if (Contains(CaptionButtonRect(2), point)) return {Kind::kMinimize, kNoTab};
  if (Contains(NewTabRect(), point)) return {Kind::kNewTab, kNoTab};
  if (point.y < Scale(metrics::kCaptionHeight, dpi_)) return {Kind::kCaption, kNoTab};
  if (Contains(AddressRect(), point)) {
    return {ActiveIsBlank() ? Kind::kCaption : Kind::kAddress, kNoTab};
  }
  const RECT list = ListRect();
  if (!Contains(list, point)) return {};
  const auto index = static_cast<size_t>((point.y - list.top + scroll_) / RowPitch());
  if (index >= model_.tabs().size()) return {};
  const RECT row = RowRect(index);
  if (!Contains(row, point)) return {};
  return {Contains(RowCloseRect(row), point) ? Kind::kTabClose : Kind::kTab,
          model_.tabs()[index].id};
}

bool Sidebar::SetHover(SidebarHit hit) {
  if (hover_ == hit) return false;
  hover_ = hit;
  return true;
}

bool Sidebar::Scroll(int wheel_delta) {
  const int before = scroll_;
  scroll_ = std::clamp(scroll_ - MulDiv(wheel_delta, 3 * RowPitch(), WHEEL_DELTA), 0, MaxScroll());
  return scroll_ != before;
}

void Sidebar::RevealActive() {
  const RECT list = ListRect();
  const RECT row = RowRect(model_.active_index());
  if (row.top < list.top) scroll_ -= static_cast<int>(list.top - row.top);
  if (row.bottom > list.bottom) scroll_ += static_cast<int>(row.bottom - list.bottom);
  scroll_ = std::clamp(scroll_, 0, MaxScroll());
}

int Sidebar::RowTop(TabId id) const {
  const auto it = std::ranges::find(model_.tabs(), id, &Tab::id);
  return static_cast<int>(RowRect(static_cast<size_t>(it - model_.tabs().begin())).top);
}

void Sidebar::SetDrag(TabId id, int row_top) {
  drag_ = id;
  const RECT list = ListRect();
  const int lowest = static_cast<int>(list.bottom) - Scale(metrics::kRowHeight, dpi_);
  drag_top_ =
      std::clamp(row_top, static_cast<int>(list.top), std::max(static_cast<int>(list.top), lowest));
}

size_t Sidebar::DropIndex() const {
  const int middle = drag_top_ + RowPitch() / 2 - static_cast<int>(ListRect().top) + scroll_;
  const auto last = static_cast<int>(model_.tabs().size()) - 1;
  return static_cast<size_t>(std::clamp(middle / RowPitch(), 0, std::max(0, last)));
}

void Sidebar::PaintCaption(Painter& painter, const Theme& theme, bool maximized) const {
  struct Button {
    Kind kind;
    const wchar_t* glyph;
    RECT rect;
  };
  const Button buttons[] = {
      {Kind::kClose, kGlyphClose, CaptionButtonRect(0)},
      {Kind::kMaximize, maximized ? kGlyphRestore : kGlyphMaximize, CaptionButtonRect(1)},
      {Kind::kMinimize, kGlyphMinimize, CaptionButtonRect(2)},
      {Kind::kNewTab, kGlyphAdd, NewTabRect()}};
  for (const Button& button : buttons) {
    COLORREF color = theme.text_muted;
    if (hover_.kind == button.kind) {
      const bool close = button.kind == Kind::kClose;
      painter.FillRound(button.rect, Radius(), close ? kCloseHover : theme.hover);
      color = close ? kWhite : theme.text;
    }
    painter.Text(button.glyph, button.rect, TextStyle::kIcon, color, TextAlign::kCenter);
  }
}

void Sidebar::PaintAddress(Painter& painter, const Theme& theme) const {
  // A blank tab has its own field, in the middle of the page.
  if (ActiveIsBlank()) return;
  const Tab& tab = *model_.Find(model_.active_id());
  const RECT rect = AddressRect();
  painter.FillRound(rect, Radius(), hover_.kind == Kind::kAddress ? theme.selected : theme.surface);
  RECT text = rect;
  InflateRect(&text, -Scale(10, dpi_), 0);
  painter.Text(DisplayHost(tab.url) + (note_ ? note_(tab) : std::wstring()), text, TextStyle::kBody,
               theme.text, TextAlign::kCenter);
}

void Sidebar::PaintIcon(Painter& painter, const Theme& theme, const Tab& tab,
                        const RECT& rect) const {
  if (tab.IsBlank()) {
    painter.StrokeRound(rect, static_cast<float>(Scale(4, dpi_)), theme.text_muted);
    return;
  }
  if (const IconImage* icon = icons_.Get(tab.url, static_cast<int>(rect.right - rect.left))) {
    painter.Image(icon->pixels.data(), icon->size, rect);
    return;
  }
  const std::wstring host = DisplayHost(tab.url);
  const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
  const IconImage& tile = icons_.Tile(TileColor(host), static_cast<int>(rect.right - rect.left));
  painter.Image(tile.pixels.data(), tile.size, rect);
  painter.Text(std::wstring_view(&letter, 1), rect, TextStyle::kTile, kWhite, TextAlign::kCenter);
}

void Sidebar::PaintRow(Painter& painter, const Theme& theme, size_t index, const RECT& row) const {
  const Tab& tab = model_.tabs()[index];
  const bool active = index == model_.active_index();
  const bool dragged = tab.id == drag_;
  const bool hovered = hover_.tab == tab.id && drag_ == kNoTab;
  if (active || hovered || dragged) {
    painter.FillRound(row, Radius(), active || dragged ? theme.selected : theme.hover);
  }
  const int size = Scale(kIconSize, dpi_);
  const int icon_left = static_cast<int>(row.left) + Scale(9, dpi_);
  const int icon_top = static_cast<int>(row.top + row.bottom - size) / 2;
  PaintIcon(painter, theme, tab, {icon_left, icon_top, icon_left + size, icon_top + size});

  const RECT close = RowCloseRect(row);
  const RECT text{icon_left + size + Scale(9, dpi_), row.top,
                  hovered ? close.left : row.right - Scale(8, dpi_), row.bottom};
  painter.Text(RowTitle(tab), text, TextStyle::kBody, active ? theme.text : theme.text_muted,
               TextAlign::kLeft);
  if (hovered) {
    const bool on_close = hover_.kind == Kind::kTabClose;
    painter.Text(kGlyphClose, close, TextStyle::kIcon, on_close ? theme.text : theme.text_muted,
                 TextAlign::kCenter);
  }
}

void Sidebar::Paint(Painter& painter, const Theme& theme, bool maximized) const {
  const RECT list = ListRect();
  const auto first = static_cast<size_t>(scroll_ / RowPitch());
  size_t dragged = model_.tabs().size();
  for (size_t i = first; i < model_.tabs().size() && RowRect(i).top < list.bottom; ++i) {
    if (model_.tabs()[i].id == drag_) {
      dragged = i;
    } else {
      PaintRow(painter, theme, i, RowRect(i));
    }
  }
  if (dragged < model_.tabs().size()) {
    RECT row = RowRect(dragged);
    OffsetRect(&row, 0, drag_top_ - static_cast<int>(row.top));
    PaintRow(painter, theme, dragged, row);
  }
  // Rows scrolled under the fixed part or past the bottom margin are painted over.
  painter.Fill({0, 0, width(), list.top}, theme.background);
  painter.Fill({0, list.bottom, width(), height_}, theme.background);
  PaintCaption(painter, theme, maximized);
  PaintAddress(painter, theme);
  painter.Fill({width() - 1, 0, width(), height_}, theme.divider);
}

}  // namespace sill
