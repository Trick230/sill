#include "ui/sidebar.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "core/history.h"
#include "core/url_input.h"

namespace sill {
namespace {

using Kind = SidebarHit::Kind;

constexpr wchar_t kGlyphMinimize[] = L"\uE921";
constexpr wchar_t kGlyphMaximize[] = L"\uE922";
constexpr wchar_t kGlyphRestore[] = L"\uE923";
constexpr wchar_t kGlyphClose[] = L"\uE8BB";
constexpr wchar_t kGlyphAdd[] = L"\uE710";
constexpr wchar_t kGlyphBack[] = L"\uE72B";
constexpr wchar_t kGlyphForward[] = L"\uE72A";
constexpr wchar_t kGlyphReload[] = L"\uE72C";
constexpr wchar_t kGlyphHistory[] = L"\uE81C";
constexpr wchar_t kGlyphDownloads[] = L"\uE896";
constexpr wchar_t kGlyphBookmarks[] = L"\uE728";
constexpr wchar_t kGlyphStar[] = L"\uE734";
constexpr wchar_t kGlyphStarFull[] = L"\uE735";
constexpr wchar_t kGlyphSettings[] = L"\uE713";
constexpr int kStarWidth = 30;
constexpr COLORREF kCloseHover = RGB(196, 43, 28);
constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr float kTurnsPerSecond = 1.25f;
constexpr float kMaxLoadingSeconds =
    30;  // a page that never finishes must not keep a timer running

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

float Sidebar::ShownTop(float content_y) const {
  return static_cast<float>(ListRect().top) + content_y - shown_scroll_.value();
}

void Sidebar::SetLoading(TabId id, bool loading) {
  if (const auto it = rows_.find(id); it != rows_.end()) {
    it->second.loading_seconds = loading ? 0.0f : -1.0f;
  }
}
void Sidebar::Sync(bool motion) {
  const bool first = rows_.empty();
  const auto pitch = static_cast<float>(RowPitch());
  // Rows whose tab is gone leave from where they are.
  for (auto it = rows_.begin(); it != rows_.end();) {
    if (model_.Find(it->first)) {
      ++it;
      continue;
    }
    if (motion) {
      it->second.presence.GoTo(false);
      leaving_.push_back(std::move(it->second));
    }
    it = rows_.erase(it);
  }
  if (!motion) leaving_.clear();

  float y = 0;
  for (const Tab& tab : model_.tabs()) {
    auto [it, added] = rows_.try_emplace(tab.id);
    Row& row = it->second;
    row.tab = tab;
    if (added || !motion) {
      row.y.Snap(y);
      row.presence.Snap(!motion || first);
      row.presence.GoTo(true);
    } else if (tab.id != drag_) {
      row.y.GoTo(y);
    }
    row.hover.GoTo(hover_.tab == tab.id && drag_ == kNoTab);
    if (!motion) row.hover.Snap(hover_.tab == tab.id && drag_ == kNoTab);
    y += pitch;
  }

  const float selected = static_cast<float>(model_.active_index()) * pitch;
  if (first || !motion) {
    new_tab_.Snap(y);
    selection_.Snap(selected);
    shown_scroll_.Snap(static_cast<float>(scroll_));
  } else {
    new_tab_.GoTo(y);
    if (drag_ == kNoTab) selection_.GoTo(selected);
    shown_scroll_.GoTo(static_cast<float>(scroll_));
  }
  for (size_t i = 0; i < kKinds; ++i) {
    const bool on = static_cast<size_t>(hover_.kind) == i;
    hovers_[i].GoTo(on);
    if (!motion) hovers_[i].Snap(on);
  }
}

bool Sidebar::Step(float seconds) {
  bool moving = false;
  for (auto& [id, row] : rows_) {
    row.y.Step(seconds, kSettle);
    row.presence.Step(seconds);
    row.hover.Step(seconds);
    moving |= row.y.moving() || row.presence.moving() || row.hover.moving();
    if (row.loading_seconds >= 0) {
      row.loading_seconds += seconds;
      if (row.loading_seconds > kMaxLoadingSeconds) row.loading_seconds = -1;
      moving = true;
    }
  }
  for (Row& row : leaving_) row.presence.Step(seconds);
  std::erase_if(leaving_, [](const Row& row) { return !row.presence.moving(); });
  turn_ = std::fmod(turn_ + seconds * kTurnsPerSecond * 6.2831853f, 6.2831853f);
  new_tab_.Step(seconds, kSettle);
  selection_.Step(seconds, kGlide);
  shown_scroll_.Step(seconds, kGlide);
  for (Fade& hover : hovers_) {
    hover.Step(seconds);
    moving |= hover.moving();
  }
  return moving || !leaving_.empty() || new_tab_.moving() || selection_.moving() ||
         shown_scroll_.moving();
}
bool Sidebar::ActiveIsBlank() const {
  const Tab* tab = model_.Find(model_.active_id());
  return !tab || tab->IsBlank();
}

RECT Sidebar::CaptionButtonRect(int from_right) const {
  const int w = Scale(metrics::kCaptionButtonWidth, dpi_);
  const int h = Scale(metrics::kNavButton, dpi_);
  const int right = left_ + width() - Scale(metrics::kMargin - 3, dpi_) - from_right * w;
  const int top = (Scale(metrics::kCaptionHeight, dpi_) - h) / 2;
  return {right - w, top, right, top + h};
}

RECT Sidebar::NavigationRect(int from_left) const {
  const int size = Scale(metrics::kNavButton, dpi_);
  const int left = left_ + Scale(metrics::kMargin - 2, dpi_) +
                   from_left * (size + Scale(metrics::kRowGap, dpi_));
  const int top = (Scale(metrics::kCaptionHeight, dpi_) - size) / 2;
  return {left, top, left + size, top + size};
}

RECT Sidebar::AddressRect() const {
  const int top = Scale(metrics::kCaptionHeight, dpi_);
  const int margin = Scale(metrics::kMargin, dpi_);
  return {left_ + margin, top, left_ + width() - margin,
          top + Scale(metrics::kAddressHeight, dpi_)};
}

RECT Sidebar::StarRect() const {
  const RECT address = AddressRect();
  return {address.right - Scale(kStarWidth, dpi_), address.top, address.right, address.bottom};
}

bool Sidebar::HasStar() const {
  const Tab* tab = model_.Find(model_.active_id());
  return !editing_ && tab && IsWorthKeeping(tab->url);
}

RECT Sidebar::FooterRect(int from_left) const {
  const int size = Scale(metrics::kNavButton, dpi_);
  const int left = left_ + Scale(metrics::kMargin - 2, dpi_) +
                   from_left * (size + Scale(metrics::kRowGap, dpi_));
  const int top = height_ - Scale(metrics::kMargin, dpi_) - size;
  return {left, top, left + size, top + size};
}

RECT Sidebar::ListRect() const {
  const RECT above = AddressRect();
  return {above.left, above.bottom + Scale(metrics::kGap, dpi_), above.right,
          std::max(above.bottom, FooterRect(0).top - Scale(metrics::kGap, dpi_))};
}

int Sidebar::RowPitch() const { return Scale(metrics::kRowHeight + metrics::kRowGap, dpi_); }

int Sidebar::MaxScroll() const {
  const RECT list = ListRect();
  const int content = (static_cast<int>(model_.tabs().size()) + 1) * RowPitch();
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
  if (point.x < left_ || point.x >= left_ + width() || point.y < 0) return {};
  if (Contains(CaptionButtonRect(0), point)) return {Kind::kClose, kNoTab};
  if (Contains(CaptionButtonRect(1), point)) return {Kind::kMaximize, kNoTab};
  if (Contains(CaptionButtonRect(2), point)) return {Kind::kMinimize, kNoTab};
  const Navigation navigation = navigation_ ? navigation_() : Navigation{};
  if (navigation.back && Contains(NavigationRect(0), point)) return {Kind::kBack, kNoTab};
  if (navigation.forward && Contains(NavigationRect(1), point)) return {Kind::kForward, kNoTab};
  if (navigation.reload && Contains(NavigationRect(2), point)) return {Kind::kReload, kNoTab};
  if (point.y < Scale(metrics::kCaptionHeight, dpi_)) return {Kind::kCaption, kNoTab};
  if (HasStar() && Contains(StarRect(), point)) return {Kind::kStar, kNoTab};
  if (Contains(AddressRect(), point)) {
    return {ActiveIsBlank() ? Kind::kCaption : Kind::kAddress, kNoTab};
  }
  if (Contains(FooterRect(0), point)) return {Kind::kHistory, kNoTab};
  if (Contains(FooterRect(1), point)) return {Kind::kDownloads, kNoTab};
  if (Contains(FooterRect(2), point)) return {Kind::kBookmarks, kNoTab};
  if (Contains(FooterRect(3), point)) return {Kind::kSettings, kNoTab};
  const RECT list = ListRect();
  if (!Contains(list, point)) return {};
  const auto index = static_cast<size_t>((point.y - list.top + scroll_) / RowPitch());
  if (index > model_.tabs().size()) return {};
  const RECT row = RowRect(index);
  if (!Contains(row, point)) return {};
  if (index == model_.tabs().size()) return {Kind::kNewTab, kNoTab};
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
  if (id == kNoTab) return;
  const RECT list = ListRect();
  const int lowest = static_cast<int>(list.bottom) - Scale(metrics::kRowHeight, dpi_);
  drag_top_ =
      std::clamp(row_top, static_cast<int>(list.top), std::max(static_cast<int>(list.top), lowest));
  // The row and the selection are under the pointer, and settle from there when it lets go.
  const auto y = static_cast<float>(drag_top_ - static_cast<int>(list.top)) + shown_scroll_.value();
  rows_[id].y.Snap(y);
  selection_.Snap(y);
}
size_t Sidebar::DropIndex() const {
  const int middle = drag_top_ + RowPitch() / 2 - static_cast<int>(ListRect().top) + scroll_;
  const auto last = static_cast<int>(model_.tabs().size()) - 1;
  return static_cast<size_t>(std::clamp(middle / RowPitch(), 0, std::max(0, last)));
}

void Sidebar::PaintButton(Painter& painter, const Theme& theme, Kind kind, const wchar_t* glyph,
                          const RECT& rect, bool enabled) const {
  const bool close = kind == Kind::kClose;
  if (const float hover = HoverOf(kind); hover > 0 && enabled) {
    painter.FillRound(rect, static_cast<float>(Scale(metrics::kButtonRadius, dpi_)),
                      Faded(close ? Color(kCloseHover) : theme.selected, hover));
  }
  Color color = enabled ? theme.text_muted : theme.text_faint;
  if (enabled && hover_.kind == kind) color = close ? Color(kWhite) : theme.text;
  painter.Text(glyph, rect, TextStyle::kIcon, color, TextAlign::kCenter);
}

void Sidebar::PaintCaption(Painter& painter, const Theme& theme, bool maximized) const {
  const Navigation navigation = navigation_ ? navigation_() : Navigation{};
  PaintButton(painter, theme, Kind::kBack, kGlyphBack, NavigationRect(0), navigation.back);
  PaintButton(painter, theme, Kind::kForward, kGlyphForward, NavigationRect(1), navigation.forward);
  PaintButton(painter, theme, Kind::kReload, kGlyphReload, NavigationRect(2), navigation.reload);
  PaintButton(painter, theme, Kind::kMinimize, kGlyphMinimize, CaptionButtonRect(2), true);
  PaintButton(painter, theme, Kind::kMaximize, maximized ? kGlyphRestore : kGlyphMaximize,
              CaptionButtonRect(1), true);
  PaintButton(painter, theme, Kind::kClose, kGlyphClose, CaptionButtonRect(0), true);
}

void Sidebar::PaintAddress(Painter& painter, const Theme& theme) const {
  // A blank tab has its own field, in the middle of the page.
  if (ActiveIsBlank()) return;
  const Tab& tab = *model_.Find(model_.active_id());
  const RECT rect = AddressRect();
  painter.FillRound(rect, Radius(), theme.surface);
  const float hover = std::max(HoverOf(Kind::kAddress), HoverOf(Kind::kStar));
  if (hover > 0) {
    painter.FillRound(rect, Radius(), Faded(theme.hover, hover));
  }
  if (editing_) return;
  RECT text = rect;
  InflateRect(&text, -Scale(HasStar() ? kStarWidth : metrics::kRowLead, dpi_), 0);
  painter.Text(DisplayHost(tab.url) + (note_ ? note_(tab) : std::wstring()), text, TextStyle::kBody,
               theme.text, TextAlign::kCenter);
  if (!HasStar()) return;
  // Always there for a page that is kept, and under the pointer for the others.
  const bool kept = bookmarked_ && bookmarked_(tab.url);
  const Color color = hover_.kind == Kind::kStar ? theme.text : theme.text_muted;
  if (kept || hover > 0) {
    painter.Text(kept ? kGlyphStarFull : kGlyphStar, StarRect(), TextStyle::kIcon,
                 Faded(color, kept ? 1.0f : hover), TextAlign::kCenter);
  }
}

void Sidebar::PaintIcon(Painter& painter, const Theme& theme, const Tab& tab, const RECT& rect,
                        float opacity) const {
  const int size = static_cast<int>(rect.right - rect.left);
  if (const IconImage* icon = icons_.Get(tab.url, size)) {
    painter.Image(icon->pixels.data(), icon->size, rect, opacity);
    return;
  }
  const std::wstring host = DisplayHost(tab.url);
  const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
  const IconImage& tile = icons_.Tile(theme.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
  painter.Image(tile.pixels.data(), tile.size, rect, opacity * 0.09f);
  painter.Text(std::wstring_view(&letter, 1), rect, TextStyle::kTile,
               Faded(theme.text_muted, opacity), TextAlign::kCenter);
}

void Sidebar::PaintRow(Painter& painter, const Theme& theme, const Tab& tab,
                       const RowLook& look) const {
  RECT row = RowRect(0);
  // A row comes in from the left as it appears.
  OffsetRect(&row, -static_cast<int>(static_cast<float>(Scale(8, dpi_)) * (1 - look.presence)),
             static_cast<int>(std::lround(look.top)) - static_cast<int>(row.top));
  if (look.hover > 0 && !look.active) {
    painter.FillRound(row, Radius(), Faded(theme.hover, look.hover * look.presence));
  }
  int left = static_cast<int>(row.left) + Scale(metrics::kRowLead, dpi_);
  if (!tab.IsBlank()) {
    const int size = Scale(metrics::kIcon, dpi_);
    const int top = static_cast<int>(row.top + row.bottom - size) / 2;
    const RECT icon{left, top, left + size, top + size};
    if (look.loading) {
      const float half = static_cast<float>(size) / 2;
      painter.Ring(static_cast<float>(left) + half, static_cast<float>(top) + half,
                   half - static_cast<float>(Scale(2, dpi_)), static_cast<float>(dpi_) / 96 * 1.5f,
                   turn_, Faded(theme.text_muted, look.presence));
    } else {
      PaintIcon(painter, theme, tab, icon, look.presence);
    }
    left += size + Scale(metrics::kGap, dpi_);
  }
  const RECT close = RowCloseRect(row);
  const bool hovered = hover_.tab == tab.id && drag_ == kNoTab;
  const RECT text{left, row.top, hovered ? close.left : row.right - Scale(metrics::kRowLead, dpi_),
                  row.bottom};
  painter.Text(RowTitle(tab), text, TextStyle::kBody,
               Faded(look.active ? theme.text : theme.text_muted, look.presence), TextAlign::kLeft);
  if (hovered) {
    const Color glyph = hover_.kind == Kind::kTabClose ? theme.text : theme.text_muted;
    painter.Text(kGlyphClose, close, TextStyle::kIcon, Faded(glyph, look.hover),
                 TextAlign::kCenter);
  }
}

void Sidebar::PaintFooter(Painter& painter, const Theme& theme) const {
  PaintButton(painter, theme, Kind::kHistory, kGlyphHistory, FooterRect(0), true);
  PaintButton(painter, theme, Kind::kDownloads, kGlyphDownloads, FooterRect(1), true);
  PaintButton(painter, theme, Kind::kBookmarks, kGlyphBookmarks, FooterRect(2), true);
  PaintButton(painter, theme, Kind::kSettings, kGlyphSettings, FooterRect(3), true);
  if (downloading_ < 0) return;
  const RECT button = FooterRect(1);
  const auto left = static_cast<float>(button.left + Scale(4, dpi_));
  const auto right = static_cast<float>(button.right - Scale(4, dpi_));
  const auto bottom = static_cast<float>(button.bottom);
  const auto line = static_cast<float>(Scale(2, dpi_));
  painter.FillRoundF(left, bottom - line, right, bottom, line / 2, theme.selected);
  painter.FillRoundF(left, bottom - line, left + (right - left) * std::min(downloading_, 1.0f),
                     bottom, line / 2, theme.text);
}

void Sidebar::PaintNewTab(Painter& painter, const Theme& theme) const {
  RECT row = RowRect(0);
  OffsetRect(&row, 0,
             static_cast<int>(std::lround(ShownTop(new_tab_.value()))) - static_cast<int>(row.top));
  const float hover = HoverOf(Kind::kNewTab);
  if (hover > 0) painter.FillRound(row, Radius(), Faded(theme.hover, hover));
  const Color color = hover_.kind == Kind::kNewTab ? theme.text_muted : theme.text_faint;
  const int left = static_cast<int>(row.left) + Scale(metrics::kRowLead, dpi_);
  const int size = Scale(metrics::kIcon, dpi_);
  painter.Text(kGlyphAdd, {left, row.top, left + size, row.bottom}, TextStyle::kIcon, color,
               TextAlign::kCenter);
  painter.Text(L"New tab",
               {left + size + Scale(metrics::kGap, dpi_), row.top, row.right, row.bottom},
               TextStyle::kBody, color, TextAlign::kLeft);
}

void Sidebar::Paint(Painter& painter, const Theme& theme, bool maximized) const {
  const RECT list = ListRect();
  const float row_height = static_cast<float>(Scale(metrics::kRowHeight, dpi_));
  const auto visible = [&](float top) {
    return top + row_height > static_cast<float>(list.top) && top < static_cast<float>(list.bottom);
  };
  painter.PushClip(list);
  RECT selection = RowRect(0);
  OffsetRect(&selection, 0,
             static_cast<int>(std::lround(ShownTop(selection_.value()))) -
                 static_cast<int>(selection.top));
  painter.FillRound(selection, Radius(), theme.selected);

  if (visible(ShownTop(new_tab_.value()))) PaintNewTab(painter, theme);
  for (const Row& row : leaving_) {
    const float top = ShownTop(row.y.value());
    if (visible(top)) {
      PaintRow(painter, theme, row.tab, {.top = top, .presence = row.presence.value()});
    }
  }
  const Row* dragged = nullptr;
  const TabId active = model_.active_id();
  const auto look = [&](const Row& row) {
    return RowLook{.top = ShownTop(row.y.value()),
                   .presence = row.presence.value(),
                   .hover = row.hover.value(),
                   .active = row.tab.id == active,
                   .loading = row.loading_seconds >= 0};
  };
  for (const auto& [id, row] : rows_) {
    if (id == drag_) {
      dragged = &row;
    } else if (visible(ShownTop(row.y.value()))) {
      PaintRow(painter, theme, row.tab, look(row));
    }
  }
  if (dragged) PaintRow(painter, theme, dragged->tab, look(*dragged));
  painter.PopClip();
  PaintCaption(painter, theme, maximized);
  PaintAddress(painter, theme);
  PaintFooter(painter, theme);
  if (!divider_) return;
  const int edge = at_right_ ? left_ : left_ + width() - 1;
  painter.Fill({edge, 0, edge + 1, height_}, theme.divider);
}
}  // namespace sill
