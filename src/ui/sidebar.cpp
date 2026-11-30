#include "ui/sidebar.h"

#include <algorithm>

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

bool Contains(const RECT& rect, POINT point) { return PtInRect(&rect, point) != FALSE; }

std::wstring RowTitle(const Tab& tab) {
  if (tab.IsBlank()) return L"New tab";
  return tab.title.empty() ? DisplayHost(tab.url) : tab.title;
}

}  // namespace

void Sidebar::SetLayout(int height, UINT dpi) {
  height_ = height;
  dpi_ = dpi;
  scroll_ = std::clamp(scroll_, 0, MaxScroll());
}

RECT Sidebar::CaptionButtonRect(int from_right) const {
  const int w = Scale(metrics::kCaptionButtonWidth, dpi_);
  const int right = width() - Scale(4, dpi_) - from_right * w;
  return {right - w, Scale(4, dpi_), right, Scale(metrics::kCaptionHeight - 6, dpi_)};
}

RECT Sidebar::AddressRect() const {
  const int top = Scale(metrics::kCaptionHeight, dpi_);
  const int margin = Scale(metrics::kMargin, dpi_);
  return {margin, top, width() - margin, top + Scale(metrics::kRowHeight, dpi_)};
}

RECT Sidebar::NewTabRect() const {
  RECT rect = AddressRect();
  OffsetRect(&rect, 0, RowPitch() + Scale(6, dpi_));
  return rect;
}

RECT Sidebar::ListRect() const {
  const RECT above = NewTabRect();
  return {above.left, above.bottom + Scale(metrics::kRowGap, dpi_), above.right,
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
  if (point.y < Scale(metrics::kCaptionHeight, dpi_)) return {Kind::kCaption, kNoTab};
  if (Contains(AddressRect(), point)) return {Kind::kAddress, kNoTab};
  if (Contains(NewTabRect(), point)) return {Kind::kNewTab, kNoTab};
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

void Sidebar::PaintCaption(Painter& painter, const Theme& theme, bool maximized) const {
  struct Button {
    Kind kind;
    const wchar_t* glyph;
  };
  const Button buttons[] = {{Kind::kClose, kGlyphClose},
                            {Kind::kMaximize, maximized ? kGlyphRestore : kGlyphMaximize},
                            {Kind::kMinimize, kGlyphMinimize}};
  int from_right = 0;
  for (const Button& button : buttons) {
    const RECT rect = CaptionButtonRect(from_right++);
    COLORREF color = theme.text_muted;
    if (hover_.kind == button.kind) {
      const bool close = button.kind == Kind::kClose;
      painter.FillRound(rect, static_cast<float>(Scale(metrics::kRadius, dpi_)),
                        close ? kCloseHover : theme.hover);
      color = close ? RGB(255, 255, 255) : theme.text;
    }
    painter.Text(button.glyph, rect, TextStyle::kIcon, color, TextAlign::kCenter);
  }
}

void Sidebar::PaintRow(Painter& painter, const Theme& theme, size_t index) const {
  const Tab& tab = model_.tabs()[index];
  const RECT row = RowRect(index);
  const bool active = index == model_.active_index();
  const bool hovered = hover_.tab == tab.id;
  if (active || hovered) {
    painter.FillRound(row, static_cast<float>(Scale(metrics::kRadius, dpi_)),
                      active ? theme.selected : theme.hover);
  }
  const RECT close = RowCloseRect(row);
  const RECT text{row.left + Scale(10, dpi_), row.top,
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
  const float radius = static_cast<float>(Scale(metrics::kRadius, dpi_));
  const RECT list = ListRect();
  const auto first = static_cast<size_t>(scroll_ / RowPitch());
  for (size_t i = first; i < model_.tabs().size() && RowRect(i).top < list.bottom; ++i) {
    PaintRow(painter, theme, i);
  }
  // Rows scrolled under the fixed part or past the bottom margin are painted over.
  painter.Fill({0, 0, width(), list.top}, theme.background);
  painter.Fill({0, list.bottom, width(), height_}, theme.background);
  PaintCaption(painter, theme, maximized);

  const RECT address = AddressRect();
  painter.FillRound(address, radius,
                    hover_.kind == Kind::kAddress ? theme.selected : theme.surface);
  const Tab* tab = model_.Find(model_.active_id());
  const bool blank = !tab || tab->IsBlank();
  RECT text = address;
  InflateRect(&text, -Scale(10, dpi_), 0);
  std::wstring label_text = L"Search or type an address";
  if (!blank) label_text = DisplayHost(tab->url) + (note_ ? note_(*tab) : std::wstring());
  painter.Text(label_text, text, TextStyle::kBody, blank ? theme.text_muted : theme.text,
               TextAlign::kLeft);

  const RECT add = NewTabRect();
  if (hover_.kind == Kind::kNewTab) painter.FillRound(add, radius, theme.hover);
  const RECT icon{add.left, add.top, add.left + Scale(32, dpi_), add.bottom};
  const RECT label{icon.right, add.top, add.right, add.bottom};
  painter.Text(kGlyphAdd, icon, TextStyle::kIcon, theme.text_muted, TextAlign::kCenter);
  painter.Text(L"New tab", label, TextStyle::kBody, theme.text_muted, TextAlign::kLeft);
}

}  // namespace sill
