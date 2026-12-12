#include "ui/sidebar.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "core/history.h"
#include "core/internal_pages.h"
#include "core/url_input.h"
#include "ui/vector_icons.h"

namespace sill {
namespace {

using Kind = SidebarHit::Kind;

constexpr wchar_t kGlyphMinimize[] = L"\uE921";
constexpr wchar_t kGlyphMaximize[] = L"\uE922";
constexpr wchar_t kGlyphRestore[] = L"\uE923";
constexpr wchar_t kGlyphClose[] = L"\uE711";
constexpr wchar_t kGlyphWindowClose[] = L"\uE8BB";  // drawn by the font, as Windows does
constexpr wchar_t kGlyphAdd[] = L"\uE710";
constexpr wchar_t kGlyphBack[] = L"\uE72B";
constexpr wchar_t kGlyphForward[] = L"\uE72A";
constexpr wchar_t kGlyphReload[] = L"\uE72C";
constexpr wchar_t kGlyphHistory[] = L"\uE81C";
constexpr wchar_t kGlyphDownloads[] = L"\uE896";
constexpr wchar_t kGlyphBookmarks[] = L"\uE728";
constexpr wchar_t kGlyphFolder[] = L"\uE8B7";
constexpr wchar_t kGlyphStar[] = L"\uE734";
constexpr wchar_t kGlyphStarFull[] = L"\uE735";
constexpr wchar_t kGlyphSettings[] = L"\uE713";
constexpr wchar_t kGlyphSound[] = L"\uE767";
constexpr wchar_t kGlyphMuted[] = L"\uE74F";
constexpr wchar_t kGlyphPin[] = L"\uE718";
constexpr wchar_t kGlyphExtensions[] = L"\uEA86";
constexpr wchar_t kGlyphMore[] = L"\uE712";
constexpr int kStarWidth = 30;
// Of the bookmarks, in device-independent pixels.
constexpr int kTileWidth = 38;  // at least
constexpr int kTileHeight = 30;
constexpr int kTileGap = 4;
constexpr size_t kTileRows = 3;
// Of the bar over the page.
constexpr int kBarTabs = 30;        // high
constexpr int kBarTile = 24;        // high
constexpr int kBarTileWidth = 170;  // at most
constexpr int kBarTabWidth = 216;   // at most, with the gap
constexpr int kBarTabLeast = 44;
constexpr int kBarTabText = 92;   // narrower ones show no cross
constexpr int kBarAddress = 620;  // at most
constexpr COLORREF kCloseHover = RGB(196, 43, 28);
constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr float kTurnsPerSecond = 1.25f;
// Of what is pressed: in quickly, and back a little slower.
constexpr TweenSpec kPressIn{0.08f};
constexpr TweenSpec kPressOut{0.16f};
constexpr float kStarDepth = 0.16f;
constexpr float kTileDepth = 0.04f;
constexpr float kMaxLoadingSeconds =
    30;  // a page that never finishes must not keep a timer running

bool Contains(const RECT& rect, POINT point) { return PtInRect(&rect, point) != FALSE; }

// Of the pages of Sill; nothing for another page.
const wchar_t* GlyphOf(InternalPage page) {
  switch (page) {
    case InternalPage::kHistory:
      return kGlyphHistory;
    case InternalPage::kDownloads:
      return kGlyphDownloads;
    case InternalPage::kBookmarks:
      return kGlyphBookmarks;
    case InternalPage::kSettings:
      return kGlyphSettings;
    default:
      return nullptr;
  }
}

std::wstring RowTitle(const Tab& tab) {
  if (tab.IsBlank()) return L"New tab";
  return tab.title.empty() ? DisplayHost(tab.url) : tab.title;
}

}  // namespace

void Sidebar::SetLayout(int height, UINT dpi) {
  height_ = height;
  if (dpi != dpi_) text_widths_.clear();
  dpi_ = dpi;
  ArrangeTiles();
  scroll_ = std::clamp(scroll_, 0, MaxScroll());
}

RECT Sidebar::Bounds() const {
  if (!is_bar()) return {left_, 0, left_ + width(), height_};
  const int tabs = Scale(metrics::kCaptionHeight + kBarTabs, dpi_);
  const int marks = bar_tiles_.empty() ? 0 : Scale(kBarTile + 4, dpi_);
  return {0, 0, bar_, tabs + marks + Scale(6, dpi_)};
}

int Sidebar::LeastWidth() const {
  if (!is_bar()) return 0;
  const int used = static_cast<int>(NavigationRect(2).right) + bar_ -
                   static_cast<int>(FooterRect(1).left) + StripHeight();
  // Not more than half a common screen, however many spaces there are.
  return std::min(used + Scale(160 + 2 * metrics::kGap, dpi_) + Scale(20, dpi_), Scale(860, dpi_));
}

// Side by side, as wide as their names. The folders keep their places when there is no room.
void Sidebar::ArrangeTiles() {
  bar_tiles_.clear();
  bar_loose_ = 0;
  if (!is_bar() || !show_bookmarks_ || !measure_) return;
  const Bookmarks& marks = Marks();
  const int top = Scale(metrics::kCaptionHeight + kBarTabs + 4, dpi_);
  const int first = Scale(metrics::kMargin - 2, dpi_);
  const int gap = Scale(kTileGap, dpi_);
  int room = bar_ - 2 * first;
  const auto wide = [&](const std::wstring& text) {
    const int lead = Scale(metrics::kRowLead, dpi_);
    const auto [known, fresh] = text_widths_.try_emplace(text, 0);
    if (fresh) known->second = measure_(text);
    return std::min(2 * lead + Scale(metrics::kIcon + metrics::kGap + 2, dpi_) + known->second,
                    Scale(kBarTileWidth, dpi_));
  };
  std::vector<int> folders;
  for (const std::wstring& folder : marks.folders()) {
    const int width = wide(folder);
    if (width + gap > room) break;
    room -= width + gap;
    folders.push_back(width);
  }
  int left = first;
  const auto put = [&](int width) {
    bar_tiles_.push_back({left, top, left + width, top + Scale(kBarTile, dpi_)});
    left += width + gap;
  };
  for (const size_t index : marks.loose()) {
    const Visit& mark = marks.items()[index];
    const int width = wide(mark.title.empty() ? DisplayHost(mark.url) : mark.title);
    if (width + gap > room) break;
    room -= width + gap;
    put(width);
    ++bar_loose_;
  }
  for (const int width : folders) put(width);
}

float Sidebar::ShownStart(float content) const {
  const RECT list = ListRect();
  return static_cast<float>(is_bar() ? list.left : list.top) + content - shown_scroll_.value();
}

RECT Sidebar::ShownRow(float start) const {
  RECT row = RowRect(0);
  const int at = static_cast<int>(std::lround(start));
  if (is_bar()) {
    const int wide = static_cast<int>(std::lround(pitch_.value())) - Scale(kTileGap, dpi_);
    return {at, row.top, at + std::max(wide, 1), row.bottom};
  }
  OffsetRect(&row, 0, at - static_cast<int>(row.top));
  return row;
}

bool Sidebar::IsInList(float start) const {
  const RECT list = ListRect();
  const RECT row = ShownRow(start);
  return is_bar() ? row.right > list.left && row.left < list.right
                  : row.bottom > list.top && row.top < list.bottom;
}

int Sidebar::ListLength() const {
  const RECT list = ListRect();
  return static_cast<int>(is_bar() ? list.right - list.left : list.bottom - list.top);
}

void Sidebar::SetLoading(TabId id, bool loading) {
  if (const auto it = rows_.find(id); it != rows_.end()) {
    it->second.loading_seconds = loading ? 0.0f : -1.0f;
  }
}
void Sidebar::Sync(bool motion) {
  const bool first = rows_.empty();
  // Where the card stands now, on the tab it was aimed at: the model may have another in front.
  float card_was = selection_.value();
  if (const auto was = rows_.find(card_tab_); was != rows_.end() && !selection_.moving()) {
    card_was = was->second.y.value();
  }
  const auto pitch = static_cast<float>(RowPitch());
  // Rows whose tab is gone leave from where they are.
  for (auto it = rows_.begin(); it != rows_.end();) {
    if (model_.IsHere(it->first)) {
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
    pitch_.Snap(pitch);
    new_tab_.Snap(y);
    selection_.Snap(selected);
    shown_scroll_.Snap(static_cast<float>(scroll_));
  } else {
    pitch_.GoTo(pitch);
    new_tab_.GoTo(y);
    // Another tab in front: the card goes there from where it was, quickly. Otherwise it is
    // where its row is.
    if (model_.active_id() != card_tab_ && drag_ == kNoTab) {
      selection_.Snap(card_was);
      selection_.GoTo(selected);
    } else if (drag_ == kNoTab) {
      selection_.GoTo(selected);
    }
    shown_scroll_.GoTo(static_cast<float>(scroll_));
  }
  card_tab_ = model_.active_id();
  for (size_t i = 0; i < kKinds; ++i) {
    const bool on = static_cast<size_t>(hover_.kind) == i;
    hovers_[i].GoTo(on);
    if (!motion) hovers_[i].Snap(on);
  }
  const bool tile = hover_.kind == Kind::kTile || hover_.kind == Kind::kSpace;
  tiles_lit_.Aim(tile ? Key(hover_.kind, hover_.tile) : 0, motion);
}

bool Sidebar::Step(float seconds) {
  bool moving = false;
  bool rings = false;
  for (auto& [id, row] : rows_) {
    row.y.Step(seconds, kSettle);
    row.presence.Step(seconds);
    row.hover.Step(seconds);
    moving |= row.y.moving() || row.presence.moving() || row.hover.moving();
    if (row.loading_seconds >= 0) {
      row.loading_seconds += seconds;
      if (row.loading_seconds > kMaxLoadingSeconds) row.loading_seconds = -1;
      rings = true;
    }
  }
  press_.Step(seconds, held_ ? kPressIn : kPressOut);
  moving |= press_.moving();
  for (Row& row : leaving_) row.presence.Step(seconds);
  std::erase_if(leaving_, [](const Row& row) { return !row.presence.moving(); });
  turn_ = std::fmod(turn_ + seconds * kTurnsPerSecond * 6.2831853f, 6.2831853f);
  new_tab_.Step(seconds, kSettle);
  pitch_.Step(seconds, kSettle);
  selection_.Step(seconds, kSwitch);
  shown_scroll_.Step(seconds, kGlide);
  for (Fade& hover : hovers_) {
    hover.Step(seconds);
    moving |= hover.moving();
  }
  moving |= tiles_lit_.Step(seconds);
  moving |= !leaving_.empty() || new_tab_.moving() || selection_.moving() ||
            shown_scroll_.moving() || pitch_.moving();
  only_rings_ = rings && !moving;
  return moving || rings;
}
void Sidebar::Press(SidebarHit hit, bool motion) {
  if (!motion || (hit.kind != Kind::kStar && hit.kind != Kind::kTile)) return;
  if (!(pressed_ == hit)) press_.Snap(0);
  pressed_ = hit;
  held_ = true;
  press_.GoTo(100);
}

bool Sidebar::Release() {
  if (!held_) return false;
  held_ = false;
  press_.GoTo(0);
  return true;
}

float Sidebar::PressScale(Kind kind, size_t tile, float depth) const {
  if (pressed_.kind != kind || (kind == Kind::kTile && pressed_.tile != tile)) return 1;
  return 1 - depth * press_.value() / 100;
}

// Where the card of the tab in front is: on its way from the one before, or with its row.
float Sidebar::CardAt() const {
  if (selection_.moving()) return selection_.value();
  const auto row = rows_.find(model_.active_id());
  return row == rows_.end() ? selection_.value() : row->second.y.value();
}

void Sidebar::PaintCard(Painter& painter, const Theme& theme, const RECT& rect) const {
  if (theme.shadow.a > 0) {
    RECT below = rect;
    OffsetRect(&below, 0, Scale(1, dpi_));
    painter.FillRound(below, Radius(), theme.shadow);
  }
  painter.FillRound(rect, Radius(), theme.raised);
  painter.StrokeRound(rect, Radius(), theme.raised_edge);
}

// Thin lines between the tabs of a bar, which give way to the one in front and to the pointer.
void Sidebar::PaintDividers(Painter& painter, const Theme& theme) const {
  const RECT card = ShownRow(ShownStart(CardAt()));
  const float gap = static_cast<float>(Scale(kTileGap, dpi_));
  const float inset = static_cast<float>(Scale(10, dpi_));
  const float line = std::max(1.0f, static_cast<float>(dpi_) / 96);
  const auto& tabs = model_.tabs();
  for (size_t i = 0; i + 1 < tabs.size(); ++i) {
    const auto here = rows_.find(tabs[i].id);
    const auto next = rows_.find(tabs[i + 1].id);
    if (here == rows_.end() || next == rows_.end() || tabs[i].id == drag_ ||
        tabs[i + 1].id == drag_) {
      continue;
    }
    const RECT row = ShownRow(ShownStart(here->second.y.value()));
    const float x = static_cast<float>(row.right) + gap / 2;
    // Out of the way of the card, by how far it is.
    const float away =
        std::max(static_cast<float>(card.left) - x, x - static_cast<float>(card.right));
    float strength = std::clamp(away / gap, 0.0f, 1.0f);
    strength *= 1 - std::max(here->second.hover.value(), next->second.hover.value());
    strength *= here->second.presence.value() * next->second.presence.value();
    if (strength <= 0) continue;
    painter.FillRoundF(x - line / 2, static_cast<float>(row.top) + inset, x + line / 2,
                       static_cast<float>(row.bottom) - inset, line / 2,
                       Faded(theme.divider, strength));
  }
}

bool Sidebar::ActiveIsBlank() const {
  const Tab* tab = model_.Find(model_.active_id());
  return !tab || tab->IsBlank();
}

RECT Sidebar::CaptionButtonRect(int from_right) const {
  const int w = Scale(metrics::kCaptionButtonWidth, dpi_);
  const int h = Scale(metrics::kNavButton, dpi_);
  const int right = Right() - Scale(metrics::kMargin - 3, dpi_) - from_right * w;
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
  if (is_bar()) {
    const int height = Scale(metrics::kAddressHeight, dpi_);
    const int above = (Scale(metrics::kCaptionHeight, dpi_) - height) / 2;
    const int from = static_cast<int>(NavigationRect(2).right) + Scale(metrics::kGap, dpi_);
    const int to =
        static_cast<int>(FooterRect(1).left) - Scale(metrics::kGap, dpi_) - StripHeight();
    // In the middle of the window, while it fits there.
    const int half = std::min({Scale(kBarAddress, dpi_) / 2, bar_ / 2 - from, to - bar_ / 2});
    if (half >= Scale(120, dpi_)) {
      return {bar_ / 2 - half, above, bar_ / 2 + half, above + height};
    }
    const int wide = std::min(std::max(to - from, 0), Scale(kBarAddress, dpi_));
    return {from, above, from + wide, above + height};
  }
  const int top = Scale(metrics::kCaptionHeight, dpi_);
  const int margin = Scale(metrics::kMargin, dpi_);
  return {left_ + margin, top, left_ + width() - margin,
          top + Scale(metrics::kAddressHeight, dpi_)};
}

RECT Sidebar::StarRect() const {
  const RECT address = AddressRect();
  return {address.right - Scale(kStarWidth, dpi_), address.top, address.right, address.bottom};
}

RECT Sidebar::SiteRect() const {
  const RECT address = AddressRect();
  return {address.left, address.top, address.left + Scale(kStarWidth, dpi_), address.bottom};
}

bool Sidebar::HasStar() const {
  const Tab* tab = model_.Find(model_.active_id());
  return !editing_ && tab && IsWorthKeeping(tab->url);
}

// Only downloads, extensions and settings stand there; the menu has history and bookmarks.
RECT Sidebar::FooterRect(int from_left) const {
  int place = 0;  // from the profile in a bar, from the left in a column
  switch (from_left) {
    case 1:
      place = is_bar() ? 2 : 0;
      break;
    case 3:
      place = 1;
      break;
    case 4:
      place = is_bar() ? 0 : 2;
      break;
    default:
      return {};
  }
  return FooterSlot(place);
}

RECT Sidebar::FooterSlot(int place) const {
  const int size = Scale(metrics::kNavButton, dpi_);
  if (is_bar()) {
    const RECT profile = ProfileRect();
    const int right = static_cast<int>(profile.left) -
                      place * (size + Scale(metrics::kRowGap, dpi_)) -
                      Scale(metrics::kRowGap, dpi_);
    return {right - size, profile.top, right, profile.bottom};
  }
  const int left =
      left_ + Scale(metrics::kMargin - 2, dpi_) + place * (size + Scale(metrics::kRowGap, dpi_));
  const int top = height_ - Scale(metrics::kMargin, dpi_) - size;
  return {left, top, left + size, top + size};
}

// In the column it is the last row; in a bar it follows the last tab, as far as there is room.
RECT Sidebar::NewTabRect() const {
  if (!is_bar()) return RowRect(model_.tabs().size());
  const RECT list = ListRect();
  const int size = Scale(metrics::kNavButton, dpi_);
  const int left = std::min(static_cast<int>(std::lround(ShownStart(new_tab_.value()))),
                            static_cast<int>(list.right));
  const int top = static_cast<int>(list.top + list.bottom - size) / 2;
  return {left, top, left + size, top + size};
}

RECT Sidebar::MoreRect() const {
  if (!is_bar()) return FooterSlot(3);  // after the others
  const int right = static_cast<int>(CaptionButtonRect(2).left) - Scale(metrics::kGap, dpi_);
  const RECT button = NavigationRect(0);
  return {right - (button.right - button.left), button.top, right, button.bottom};
}

RECT Sidebar::ProfileRect() const {
  if (is_bar()) {
    const int right = static_cast<int>(MoreRect().left) - Scale(metrics::kRowGap, dpi_);
    const RECT button = NavigationRect(0);
    return {right - (button.right - button.left), button.top, right, button.bottom};
  }
  const RECT button = FooterSlot(0);
  const int size = static_cast<int>(button.right - button.left);
  const int right = left_ + width() - Scale(metrics::kMargin - 2, dpi_);
  return {right - size, button.top, right, button.bottom};
}

int Sidebar::SpaceColumns() const {
  if (is_bar()) return std::max(1, static_cast<int>(spaces_.tiles.size()));
  const int room = width() - 2 * Scale(metrics::kMargin - 2, dpi_);
  return std::max(1, room / Scale(metrics::kNavButton + metrics::kRowGap, dpi_));
}

// How much of the column the spaces take, or how wide they are in a bar.
int Sidebar::StripHeight() const {
  if (spaces_.tiles.empty()) return 0;
  if (is_bar()) {
    return static_cast<int>(spaces_.tiles.size()) *
               Scale(metrics::kNavButton + metrics::kRowGap, dpi_) +
           Scale(metrics::kGap, dpi_);
  }
  const int columns = SpaceColumns();
  const int rows = (static_cast<int>(spaces_.tiles.size()) + columns - 1) / columns;
  return rows * Scale(metrics::kNavButton + metrics::kRowGap, dpi_) + Scale(metrics::kGap, dpi_);
}

RECT Sidebar::SpaceRect(size_t index) const {
  const int columns = SpaceColumns();
  const int pitch = Scale(metrics::kNavButton + metrics::kRowGap, dpi_);
  const int size = Scale(metrics::kNavButton, dpi_);
  if (is_bar()) {
    const RECT button = FooterRect(1);
    const int start = static_cast<int>(button.left) - Scale(metrics::kGap, dpi_) - StripHeight();
    const int from = start + static_cast<int>(index) * pitch;
    return {from, button.top, from + size, button.bottom};
  }
  const int top = static_cast<int>(FooterSlot(0).top) - StripHeight() +
                  static_cast<int>(index) / columns * pitch;
  const int left =
      left_ + Scale(metrics::kMargin - 2, dpi_) + static_cast<int>(index) % columns * pitch;
  return {left, top, left + size, top + size};
}

void Sidebar::PaintSpaces(Painter& painter, const Theme& theme) const {
  const auto radius = static_cast<float>(Scale(metrics::kButtonRadius, dpi_));
  for (size_t i = 0; i < spaces_.tiles.size(); ++i) {
    const SpaceTile& tile = spaces_.tiles[i];
    const RECT rect = SpaceRect(i);
    const bool lit = hover_.kind == Kind::kSpace && hover_.tile == i;
    if (tile.active) {
      painter.FillRound(rect, radius, theme.selected);
    } else if (const float light = TileLit(Kind::kSpace, i); light > 0) {
      painter.FillRound(rect, radius, Faded(theme.hover, light));
    }
    const Color plain = tile.active || lit ? theme.text : theme.text_muted;
    painter.Text(tile.glyph, rect, TextStyle::kIcon,
                 tile.tint.a > 0 ? Faded(tile.tint, tile.active || lit ? 1.0f : 0.75f) : plain,
                 TextAlign::kCenter);
  }
  const RECT button = ProfileRect();
  if (const float hover = HoverOf(Kind::kProfile); hover > 0) {
    painter.FillRound(button, radius, Faded(theme.selected, hover));
  }
  RECT disc = button;
  InflateRect(&disc, -Scale(5, dpi_), -Scale(5, dpi_));
  painter.FillRound(disc, static_cast<float>(disc.right - disc.left) / 2, theme.selected);
  painter.Text(spaces_.profile, disc, TextStyle::kTile,
               hover_.kind == Kind::kProfile ? theme.text : theme.text_muted, TextAlign::kCenter);
}

const Bookmarks& Sidebar::Marks() const {
  static const Bookmarks none;
  return bookmarks_ ? bookmarks_() : none;
}

size_t Sidebar::LooseTiles() const {
  if (is_bar()) return std::min(bar_loose_, Marks().loose().size());
  return TileCount() - std::min(Marks().folders().size(), TileCount());
}

size_t Sidebar::TileBookmark(size_t tile) const {
  return tile < LooseTiles() ? Marks().loose()[tile] : kNoBookmark;
}

const std::wstring* Sidebar::TileFolder(size_t tile) const {
  const size_t loose = LooseTiles();
  return tile >= loose && tile < TileCount() ? &Marks().folders()[tile - loose] : nullptr;
}

std::wstring Sidebar::TileText(size_t tile) const {
  if (const std::wstring* folder = TileFolder(tile)) return *folder;
  const Visit& mark = Marks().items()[TileBookmark(tile)];
  return mark.title.empty() ? DisplayHost(mark.url) : mark.title;
}

int Sidebar::TileColumns() const {
  const RECT row = AddressRect();
  const int gap = Scale(kTileGap, dpi_);
  return std::max(1,
                  (static_cast<int>(row.right - row.left) + gap) / (Scale(kTileWidth, dpi_) + gap));
}

size_t Sidebar::TileCount() const {
  if (!show_bookmarks_) return 0;
  if (is_bar()) {
    const size_t folders = std::min(bar_tiles_.size() - bar_loose_, Marks().folders().size());
    return LooseTiles() + folders;
  }
  // The folders keep their places when there are more bookmarks than room.
  const size_t room = static_cast<size_t>(TileColumns()) * kTileRows;
  const size_t folders = std::min(Marks().folders().size(), room);
  return folders + std::min(Marks().loose().size(), room - folders);
}

int Sidebar::GridHeight() const {
  const int count = static_cast<int>(TileCount());
  if (count == 0) return 0;
  const int rows = (count + TileColumns() - 1) / TileColumns();
  return rows * Scale(kTileHeight, dpi_) + (rows - 1) * Scale(kTileGap, dpi_) +
         Scale(metrics::kGap, dpi_);
}

RECT Sidebar::TileRect(size_t index) const {
  if (is_bar()) return bar_tiles_[index];
  const RECT row = AddressRect();
  const int columns = TileColumns();
  const int gap = Scale(kTileGap, dpi_);
  const int space = static_cast<int>(row.right - row.left) + gap;
  const int column = static_cast<int>(index) % columns;
  // The edges are worked out one by one, so that the last one ends with the row.
  const int left = static_cast<int>(row.left) + space * column / columns;
  const int right = static_cast<int>(row.left) + space * (column + 1) / columns - gap;
  const int top = static_cast<int>(row.bottom) + Scale(metrics::kGap, dpi_) +
                  static_cast<int>(index) / columns * (Scale(kTileHeight, dpi_) + gap);
  return {left, top, right, top + Scale(kTileHeight, dpi_)};
}

size_t Sidebar::FolderTileAt(POINT point) const {
  for (size_t i = LooseTiles(); i < TileCount(); ++i) {
    if (Contains(TileRect(i), point)) return i;
  }
  return kNoBookmark;
}

size_t Sidebar::NearestTile(POINT point, bool folder) const {
  const size_t first = folder ? LooseTiles() : 0;
  const size_t end = folder ? TileCount() : LooseTiles();
  size_t nearest = first;
  int64_t least = -1;
  for (size_t i = first; i < end; ++i) {
    const RECT tile = TileRect(i);
    const int64_t x = point.x - (tile.left + tile.right) / 2;
    const int64_t y = point.y - (tile.top + tile.bottom) / 2;
    if (least >= 0 && x * x + y * y >= least) continue;
    least = x * x + y * y;
    nearest = i;
  }
  return nearest;
}

RECT Sidebar::FolderRect(const std::wstring& folder) const {
  for (size_t i = LooseTiles(); i < TileCount(); ++i) {
    if (*TileFolder(i) == folder) return TileRect(i);
  }
  return {};
}

RECT Sidebar::ListRect() const {
  if (is_bar()) {
    // With room at the end for the button of a new tab.
    const int side = Scale(metrics::kMargin - 2, dpi_);
    const int from = Scale(metrics::kCaptionHeight, dpi_);
    const int end = bar_ - side - Scale(metrics::kNavButton + kTileGap, dpi_);
    return {side, from, std::max(side, end), from + Scale(kBarTabs, dpi_)};
  }
  const RECT above = AddressRect();
  const LONG top = above.bottom + Scale(metrics::kGap, dpi_) + GridHeight();
  return {above.left, top, above.right,
          std::max(top, FooterSlot(0).top - Scale(metrics::kGap, dpi_) - StripHeight())};
}

int Sidebar::RowPitch() const {
  if (!is_bar()) return Scale(metrics::kRowHeight + metrics::kRowGap, dpi_);
  // All as wide, less the more there are.
  const int count = std::max(1, static_cast<int>(model_.tabs().size()));
  return std::clamp(ListLength() / count, Scale(kBarTabLeast, dpi_), Scale(kBarTabWidth, dpi_));
}

int Sidebar::MaxScroll() const {
  // In the column the button for a new tab is one more.
  const int rows = static_cast<int>(model_.tabs().size()) + (is_bar() ? 0 : 1);
  return std::max(0, rows * RowPitch() - ListLength());
}

RECT Sidebar::RowRect(size_t index) const {
  const RECT list = ListRect();
  if (is_bar()) {
    const int left = static_cast<int>(list.left) + static_cast<int>(index) * RowPitch() - scroll_;
    return {left, list.top, left + RowPitch() - Scale(kTileGap, dpi_), list.bottom};
  }
  const int top = static_cast<int>(list.top) + static_cast<int>(index) * RowPitch() - scroll_;
  return {list.left, top, list.right, top + Scale(metrics::kRowHeight, dpi_)};
}

RECT Sidebar::RowSoundRect(const RECT& row) const {
  RECT rect = RowCloseRect(row);
  const LONG size = rect.right - rect.left;
  rect.left -= size;
  rect.right -= size;
  return rect;
}

RECT Sidebar::RowCloseRect(const RECT& row) const {
  return {row.right - Scale(30, dpi_), row.top, row.right, row.bottom};
}

SidebarHit Sidebar::HitTest(POINT point) const {
  const RECT bounds = Bounds();
  if (point.x < bounds.left || point.x >= bounds.right || point.y < 0 ||
      (is_bar() && point.y >= bounds.bottom)) {
    return {};
  }
  if (Contains(CaptionButtonRect(0), point)) return {Kind::kClose, kNoTab};
  if (Contains(CaptionButtonRect(1), point)) return {Kind::kMaximize, kNoTab};
  if (Contains(CaptionButtonRect(2), point)) return {Kind::kMinimize, kNoTab};
  const Navigation navigation = navigation_ ? navigation_() : Navigation{};
  if (navigation.back && Contains(NavigationRect(0), point)) return {Kind::kBack, kNoTab};
  if (navigation.forward && Contains(NavigationRect(1), point)) return {Kind::kForward, kNoTab};
  if (navigation.reload && Contains(NavigationRect(2), point)) return {Kind::kReload, kNoTab};
  if (!is_bar() && point.y < Scale(metrics::kCaptionHeight, dpi_)) return {Kind::kCaption, kNoTab};
  if (is_bar() && Contains(NewTabRect(), point)) return {Kind::kNewTab, kNoTab};
  if (HasStar() && Contains(StarRect(), point)) return {Kind::kStar, kNoTab};
  if (HasStar() && Contains(SiteRect(), point)) return {Kind::kSite, kNoTab};
  if (Contains(AddressRect(), point)) {
    return {ActiveIsBlank() ? Kind::kCaption : Kind::kAddress, kNoTab};
  }
  for (size_t i = 0; i < TileCount(); ++i) {
    if (Contains(TileRect(i), point)) return {.kind = Kind::kTile, .tile = i};
  }
  for (size_t i = 0; i < spaces_.tiles.size(); ++i) {
    if (Contains(SpaceRect(i), point)) return {.kind = Kind::kSpace, .tile = i};
  }
  if (Contains(ProfileRect(), point)) return {Kind::kProfile, kNoTab};
  if (Contains(MoreRect(), point)) return {Kind::kMore, kNoTab};
  if (Contains(FooterRect(0), point)) return {Kind::kHistory, kNoTab};
  if (Contains(FooterRect(1), point)) return {Kind::kDownloads, kNoTab};
  if (Contains(FooterRect(2), point)) return {Kind::kBookmarks, kNoTab};
  if (Contains(FooterRect(3), point)) return {Kind::kExtensions, kNoTab};
  if (Contains(FooterRect(4), point)) return {Kind::kSettings, kNoTab};
  // The window is moved by what is empty in a bar.
  const SidebarHit empty = is_bar() ? SidebarHit{Kind::kCaption, kNoTab} : SidebarHit{};
  const RECT list = ListRect();
  if (!Contains(list, point)) return empty;
  const int from = static_cast<int>(is_bar() ? list.left : list.top);
  const auto index = static_cast<size_t>((Along(point) - from + scroll_) / RowPitch());
  if (index > model_.tabs().size() || (is_bar() && index == model_.tabs().size())) return empty;
  const RECT row = RowRect(index);
  if (!Contains(row, point)) return empty;
  if (index == model_.tabs().size()) return {Kind::kNewTab, kNoTab};
  const Tab& tab = model_.tabs()[index];
  // No room for buttons: the whole of it is the tab.
  if (is_bar() && row.right - row.left < Scale(kBarTabText, dpi_)) return {Kind::kTab, tab.id};
  if ((tab.sounding || tab.muted) && Contains(RowSoundRect(row), point)) {
    return {Kind::kTabSound, tab.id};
  }
  return {!tab.pinned && Contains(RowCloseRect(row), point) ? Kind::kTabClose : Kind::kTab, tab.id};
}

std::vector<AccessibleItem> Sidebar::AccessibleItems() const {
  using Role = AccessibleRole;
  std::vector<AccessibleItem> out;
  const auto add = [&out](Kind kind, int which, Role role, std::wstring name, const RECT& rect,
                          std::wstring help = {}) {
    out.push_back({.kind = static_cast<int>(kind),
                   .which = which,
                   .role = role,
                   .name = std::move(name),
                   .help = std::move(help),
                   .rect = rect});
    return &out.back();
  };
  const Navigation navigation = navigation_ ? navigation_() : Navigation{};
  if (navigation.back) add(Kind::kBack, 0, Role::kButton, L"Back", NavigationRect(0), L"Alt+Left");
  if (navigation.forward) {
    add(Kind::kForward, 0, Role::kButton, L"Forward", NavigationRect(1), L"Alt+Right");
  }
  if (navigation.reload) add(Kind::kReload, 0, Role::kButton, L"Reload", NavigationRect(2), L"F5");
  add(Kind::kMinimize, 0, Role::kButton, L"Minimize", CaptionButtonRect(2));
  add(Kind::kMaximize, 0, Role::kButton, L"Maximize", CaptionButtonRect(1));
  add(Kind::kClose, 0, Role::kButton, L"Close", CaptionButtonRect(0));
  if (!ActiveIsBlank()) {
    const Tab& tab = *model_.Find(model_.active_id());
    add(Kind::kAddress, 0, Role::kButton, L"Address " + DisplayHost(tab.url), AddressRect(),
        tab.url + L", Ctrl+L");
    if (HasStar()) {
      add(Kind::kStar, 0, Role::kButton,
          Marks().Contains(tab.url) ? L"Remove bookmark" : L"Bookmark this page", StarRect(),
          L"Ctrl+D");
      add(Kind::kSite, 0, Role::kButton, L"Site settings", SiteRect());
    }
  }
  for (size_t i = 0; i < TileCount(); ++i) {
    const int which = static_cast<int>(i);
    if (const std::wstring* folder = TileFolder(i)) {
      add(Kind::kTile, which, Role::kButton, *folder, TileRect(i), L"Folder of bookmarks");
    } else {
      const Visit& mark = Marks().items()[TileBookmark(i)];
      add(Kind::kTile, which, Role::kButton,
          mark.title.empty() ? DisplayHost(mark.url) : mark.title, TileRect(i),
          L"Bookmark, " + DisplayHost(mark.url));
    }
  }
  const RECT list = ListRect();
  const auto& tabs = model_.tabs();
  for (size_t i = 0; i <= tabs.size(); ++i) {
    const RECT row = RowRect(i);
    const bool hidden = is_bar() ? row.right <= list.left || row.left >= list.right
                                 : row.bottom <= list.top || row.top >= list.bottom;
    if (i == tabs.size()) {
      add(Kind::kNewTab, 0, Role::kButton, L"New tab", NewTabRect(), L"Ctrl+T")->offscreen =
          hidden && !is_bar();
      break;
    }
    const Tab& tab = tabs[i];
    const int which = static_cast<int>(tab.id & 0x7FFFFFFF);
    std::wstring help = tab.pinned ? L"Pinned" : L"";
    if (tab.muted || tab.sounding) {
      help += std::wstring(help.empty() ? L"" : L", ") + (tab.muted ? L"Muted" : L"Playing sound");
    }
    // Groups are colours, so a tab says which one it is in, as they stand together.
    constexpr const wchar_t* kGroupNames[TabModel::kGroups] = {L"",      L"blue", L"green",
                                                               L"amber", L"red",  L"purple"};
    if (tab.group > 0 && tab.group < TabModel::kGroups) {
      help += std::wstring(help.empty() ? L"" : L", ") + L"In the " + kGroupNames[tab.group] +
              L" group";
    }
    const std::wstring name = !tab.title.empty() ? tab.title
                              : tab.IsBlank()    ? L"New tab"
                                                 : DisplayHost(tab.url);
    AccessibleItem* item = add(Kind::kTab, which, Role::kTabItem, name, row, help);
    item->selected = tab.id == model_.active_id();
    item->offscreen = hidden;
    if (tab.sounding || tab.muted) {
      add(Kind::kTabSound, which, Role::kButton, tab.muted ? L"Unmute tab" : L"Mute tab",
          RowSoundRect(row), name)
          ->offscreen = hidden;
    }
    if (!tab.pinned) {
      add(Kind::kTabClose, which, Role::kButton, L"Close tab", RowCloseRect(row), name)->offscreen =
          hidden;
    }
  }
  for (size_t i = 0; i < spaces_.tiles.size(); ++i) {
    const SpaceTile& tile = spaces_.tiles[i];
    AccessibleItem* item = add(Kind::kSpace, static_cast<int>(i), Role::kTabItem,
                               tile.name.empty() ? L"Space " + std::to_wstring(i + 1) : tile.name,
                               SpaceRect(i), L"Space");
    item->selected = tile.active;
  }
  add(Kind::kDownloads, 0, Role::kButton, L"Downloads", FooterRect(1), L"Ctrl+J");
  add(Kind::kExtensions, 0, Role::kButton, L"Extensions", FooterRect(3));
  add(Kind::kSettings, 0, Role::kButton, L"Settings", FooterRect(4), L"Ctrl+,");
  add(Kind::kMore, 0, Role::kButton, L"More", MoreRect());
  add(Kind::kProfile, 0, Role::kButton, L"Profiles and spaces", ProfileRect());
  return out;
}

bool Sidebar::SetHover(SidebarHit hit) {
  if (hover_ == hit) return false;
  hover_ = hit;
  return true;
}

bool Sidebar::Scroll(int wheel_delta) {
  const int before = scroll_;
  const int step = is_bar() ? RowPitch() : 3 * RowPitch();
  scroll_ = std::clamp(scroll_ - MulDiv(wheel_delta, step, WHEEL_DELTA), 0, MaxScroll());
  return scroll_ != before;
}

void Sidebar::RevealActive() {
  const RECT list = ListRect();
  const RECT row = RowRect(model_.active_index());
  const LONG before = is_bar() ? list.left - row.left : list.top - row.top;
  const LONG after = is_bar() ? row.right - list.right : row.bottom - list.bottom;
  if (before > 0) scroll_ -= static_cast<int>(before);
  if (after > 0) scroll_ += static_cast<int>(after);
  scroll_ = std::clamp(scroll_, 0, MaxScroll());
}

int Sidebar::RowStart(TabId id) const {
  const auto it = std::ranges::find(model_.tabs(), id, &Tab::id);
  const RECT row = RowRect(static_cast<size_t>(it - model_.tabs().begin()));
  return static_cast<int>(is_bar() ? row.left : row.top);
}

void Sidebar::SetDrag(TabId id, int start) {
  drag_ = id;
  if (id == kNoTab) return;
  const RECT list = ListRect();
  const int first = static_cast<int>(is_bar() ? list.left : list.top);
  // As far as the list goes, and in a bar as far as there are tabs.
  const int tabs = static_cast<int>(model_.tabs().size()) * RowPitch();
  const int length = is_bar() ? std::min(ListLength(), tabs) : ListLength();
  const int row = is_bar() ? RowPitch() : Scale(metrics::kRowHeight, dpi_);
  drag_start_ = std::clamp(start, first, std::max(first, first + length - row));
  // The row and the selection are under the pointer, and settle from there when it lets go.
  const auto at = static_cast<float>(drag_start_ - first) + shown_scroll_.value();
  rows_[id].y.Snap(at);
  selection_.Snap(at);
}

size_t Sidebar::DropIndex() const {
  const RECT list = ListRect();
  const int first = static_cast<int>(is_bar() ? list.left : list.top);
  const int middle = drag_start_ + RowPitch() / 2 - first + scroll_;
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
  PaintButton(painter, theme, Kind::kClose, kGlyphWindowClose, CaptionButtonRect(0), true);
}

void Sidebar::PaintAddress(Painter& painter, const Theme& theme) const {
  if (!is_bar() && hover_.kind == Kind::kTile && hover_.tile < TileCount() && !editing_) {
    // The name of the bookmark or folder under the pointer, which shows only its icon.
    const std::wstring text = TileText(hover_.tile);
    const RECT row = AddressRect();
    if (!ActiveIsBlank()) painter.FillRound(row, Radius(), theme.surface);
    RECT name = row;
    InflateRect(&name, -Scale(metrics::kRowLead, dpi_), 0);
    painter.Text(text, name, TextStyle::kBody, theme.text_muted, TextAlign::kCenter);
    return;
  }
  // A blank tab has its own field, in the middle of the page.
  if (ActiveIsBlank()) return;
  const Tab& tab = *model_.Find(model_.active_id());
  const RECT rect = AddressRect();
  painter.FillRound(rect, Radius(), theme.surface);
  const float hover =
      std::max({HoverOf(Kind::kAddress), HoverOf(Kind::kStar), HoverOf(Kind::kSite)});
  if (hover > 0) {
    painter.FillRound(rect, Radius(), Faded(theme.hover, hover));
  }
  if (editing_) return;
  RECT text = rect;
  InflateRect(&text, -Scale(HasStar() ? kStarWidth : metrics::kRowLead, dpi_), 0);
  painter.Text(DisplayHost(tab.url) + (note_ ? note_(tab) : std::wstring()), text, TextStyle::kBody,
               theme.text, TextAlign::kCenter);
  if (!HasStar()) return;
  // The site's own button, always there, as quiet as the rest.
  {
    RECT site = SiteRect();
    InflateRect(&site, -Scale(3, dpi_), -Scale(4, dpi_));
    if (const float lit = HoverOf(Kind::kSite); lit > 0) {
      painter.FillRound(site, static_cast<float>(Scale(metrics::kButtonRadius, dpi_)),
                        Faded(theme.hover, lit));
    }
    painter.Text(kGlyphTune, SiteRect(), TextStyle::kIcon,
                 hover_.kind == Kind::kSite ? theme.text : theme.text_muted, TextAlign::kCenter);
  }
  // Full for a page that is kept, an outline for the others.
  const bool kept = Marks().Contains(tab.url);
  const Color color = kept || hover_.kind == Kind::kStar ? theme.text : theme.text_muted;
  {  // always there, as the button of the site is
    const RECT star = StarRect();
    painter.PushScale(static_cast<float>(star.left + star.right) / 2,
                      static_cast<float>(star.top + star.bottom) / 2,
                      PressScale(Kind::kStar, 0, kStarDepth));
    painter.Text(kept ? kGlyphStarFull : kGlyphStar, star, TextStyle::kIcon, color,
                 TextAlign::kCenter);
    painter.PopScale();
  }
}

void Sidebar::PaintTiles(Painter& painter, const Theme& theme) const {
  const size_t count = LooseTiles();
  // Both bookmarks or both folders, also when there are others than at the start of the drag.
  const bool moving = tile_from_ != tile_to_ && tile_from_ < TileCount() &&
                      tile_to_ < TileCount() && (tile_from_ < count) == (tile_to_ < count);
  const bool dragging = moving || tile_into_ != kNoBookmark;
  // Which one stands at a place, once the dragged one is let go.
  const auto standing = [&](size_t i) {
    if (!moving) return i;
    if (i == tile_to_) return tile_from_;
    if (tile_from_ < tile_to_ && i >= tile_from_ && i < tile_to_) return i + 1;
    if (tile_from_ > tile_to_ && i > tile_to_ && i <= tile_from_) return i - 1;
    return i;
  };
  // In a bar the name stands beside the icon, and nothing is behind them.
  const auto icon_in = [this](const RECT& rect) {
    const int size = Scale(metrics::kIcon, dpi_);
    const int left = is_bar() ? static_cast<int>(rect.left) + Scale(metrics::kRowLead, dpi_)
                              : static_cast<int>(rect.left + rect.right - size) / 2;
    const int top = static_cast<int>(rect.top + rect.bottom - size) / 2;
    return RECT{left, top, left + size, top + size};
  };
  const auto name_in = [&](const RECT& rect, const std::wstring& text, float hover) {
    if (!is_bar()) return;
    const RECT icon = icon_in(rect);
    painter.Text(text,
                 {icon.right + Scale(metrics::kGap, dpi_), rect.top,
                  rect.right - Scale(metrics::kRowLead - 4, dpi_), rect.bottom},
                 TextStyle::kBody, hover > 0 ? theme.text : theme.text_muted, TextAlign::kLeft);
  };
  const auto scaled = [&](const RECT& rect, size_t tile) {
    painter.PushScale(static_cast<float>(rect.left + rect.right) / 2,
                      static_cast<float>(rect.top + rect.bottom) / 2,
                      PressScale(Kind::kTile, tile, kTileDepth));
  };
  for (size_t i = count; i < TileCount(); ++i) {
    const RECT rect = TileRect(i);
    scaled(rect, i);
    if (!is_bar()) painter.FillRound(rect, Radius(), theme.surface);
    // Folders look the same in the column: the place of a dragged one is lit too.
    const bool target = i == tile_into_ || (moving && i == tile_to_);
    const float hover = target ? 1.0f : dragging ? 0.0f : TileLit(Kind::kTile, i);
    if (hover > 0) {
      painter.FillRound(rect, Radius(), target ? theme.selected : Faded(theme.hover, hover));
    }
    painter.Text(kGlyphFolder, is_bar() ? icon_in(rect) : rect, TextStyle::kIcon,
                 hover > 0 ? theme.text : theme.text_muted, TextAlign::kCenter);
    name_in(rect, TileText(standing(i)), hover);
    painter.PopScale();
  }
  for (size_t i = 0; i < count; ++i) {
    const size_t which = standing(i);
    const std::wstring& url = Marks().items()[TileBookmark(which)].url;
    const RECT rect = TileRect(i);
    scaled(rect, i);
    if (!is_bar()) painter.FillRound(rect, Radius(), theme.surface);
    const float lit = dragging ? 0.0f : TileLit(Kind::kTile, i);
    if (lit > 0) painter.FillRound(rect, Radius(), Faded(theme.hover, lit));
    PaintIcon(painter, theme, url, icon_in(rect), 1);
    name_in(rect, TileText(which), lit);
    painter.PopScale();
  }
}

void Sidebar::PaintIcon(Painter& painter, const Theme& theme, const std::wstring& url,
                        const RECT& rect, float opacity) const {
  const int size = static_cast<int>(rect.right - rect.left);
  if (const wchar_t* glyph = GlyphOf(InternalPageOf(url))) {
    painter.Text(glyph, rect, TextStyle::kIcon, Faded(theme.text_muted, opacity),
                 TextAlign::kCenter);
    return;
  }
  if (const IconImage* icon = icons_.Get(url, size)) {
    painter.Image(icon->pixels.data(), icon->size, rect, opacity);
    return;
  }
  const std::wstring host = DisplayHost(url);
  const wchar_t letter = static_cast<wchar_t>(std::towupper(host.empty() ? L'?' : host[0]));
  const IconImage& tile = icons_.Tile(theme.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), size);
  painter.Image(tile.pixels.data(), tile.size, rect, opacity * 0.09f);
  painter.Text(std::wstring_view(&letter, 1), rect, TextStyle::kTile,
               Faded(theme.text_muted, opacity), TextAlign::kCenter);
}

void Sidebar::PaintRow(Painter& painter, const Theme& theme, const Tab& tab,
                       const RowLook& look) const {
  RECT row = ShownRow(look.start);
  // A row comes in from the left as it appears, and from below in a bar.
  const int away = static_cast<int>(static_cast<float>(Scale(8, dpi_)) * (1 - look.presence));
  OffsetRect(&row, is_bar() ? 0 : -away, is_bar() ? away : 0);
  const bool narrow = is_bar() && row.right - row.left < Scale(kBarTabText, dpi_);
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
      PaintIcon(painter, theme, tab.url, icon, look.presence);
    }
    left += size + Scale(metrics::kGap, dpi_);
  }
  const RECT close = RowCloseRect(row);
  const bool hovered = hover_.tab == tab.id && drag_ == kNoTab;
  // In a bar the tab in front always has its cross.
  const bool closes = (hovered || (is_bar() && look.active)) && !tab.pinned && !narrow;
  const bool sounds = (tab.sounding || tab.muted) && !narrow;
  const RECT sound = RowSoundRect(row);
  const RECT text{left, row.top,
                  sounds ? sound.left
                  : closes || (tab.pinned && !narrow)
                      ? close.left
                      : row.right - Scale(narrow ? 4 : metrics::kRowLead, dpi_),
                  row.bottom};
  if (tab.group > 0) {
    const int bar = Scale(3, dpi_);
    const int inset = Scale(8, dpi_);
    painter.FillRoundF(
        static_cast<float>(row.left + Scale(2, dpi_)), static_cast<float>(row.top + inset),
        static_cast<float>(row.left + Scale(2, dpi_) + bar), static_cast<float>(row.bottom - inset),
        static_cast<float>(bar) / 2, Faded(SpaceTint(tab.group), look.presence));
  }
  if (sounds) {
    const bool on_sound = hovered && hover_.kind == Kind::kTabSound;
    painter.Text(tab.muted ? kGlyphMuted : kGlyphSound, sound, TextStyle::kIcon,
                 Faded(on_sound ? theme.text : theme.text_muted, look.presence),
                 TextAlign::kCenter);
  }
  if (tab.pinned && !narrow) {
    painter.Text(kGlyphPin, close, TextStyle::kIcon, Faded(theme.text_faint, look.presence),
                 TextAlign::kCenter);
  }
  painter.Text(RowTitle(tab), text, TextStyle::kBody,
               Faded(look.active ? theme.text : theme.text_muted, look.presence), TextAlign::kLeft);
  if (closes) {
    const Color glyph = hovered && hover_.kind == Kind::kTabClose ? theme.text : theme.text_muted;
    painter.Text(kGlyphClose, close, TextStyle::kSmallIcon,
                 Faded(glyph, is_bar() && look.active ? look.presence : look.hover),
                 TextAlign::kCenter);
  }
}

void Sidebar::PaintFooter(Painter& painter, const Theme& theme) const {
  PaintButton(painter, theme, Kind::kDownloads, kGlyphDownloads, FooterRect(1), true);
  PaintButton(painter, theme, Kind::kExtensions, kGlyphExtensions, FooterRect(3), true);
  PaintButton(painter, theme, Kind::kSettings, kGlyphSettings, FooterRect(4), true);
  PaintButton(painter, theme, Kind::kMore, kGlyphMore, MoreRect(), true);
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
  const RECT row = ShownRow(ShownStart(new_tab_.value()));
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
  painter.PushClip(list);
  if (is_bar()) PaintDividers(painter, theme);
  PaintCard(painter, theme, ShownRow(ShownStart(CardAt())));

  if (!is_bar() && IsInList(ShownStart(new_tab_.value()))) PaintNewTab(painter, theme);
  for (const Row& row : leaving_) {
    const float start = ShownStart(row.y.value());
    if (IsInList(start)) {
      PaintRow(painter, theme, row.tab, {.start = start, .presence = row.presence.value()});
    }
  }
  const Row* dragged = nullptr;
  const TabId active = model_.active_id();
  const auto look = [&](const Row& row) {
    return RowLook{.start = ShownStart(row.y.value()),
                   .presence = row.presence.value(),
                   .hover = row.hover.value(),
                   .active = row.tab.id == active,
                   .loading = row.loading_seconds >= 0};
  };
  for (const auto& [id, row] : rows_) {
    if (id == drag_) {
      dragged = &row;
    } else if (IsInList(ShownStart(row.y.value()))) {
      PaintRow(painter, theme, row.tab, look(row));
    }
  }
  if (dragged) PaintRow(painter, theme, dragged->tab, look(*dragged));
  painter.PopClip();
  PaintCaption(painter, theme, maximized);
  PaintAddress(painter, theme);
  PaintTiles(painter, theme);
  PaintFooter(painter, theme);
  PaintSpaces(painter, theme);
  if (is_bar()) PaintButton(painter, theme, Kind::kNewTab, kGlyphAdd, NewTabRect(), true);
  if (!divider_) return;
  if (is_bar()) {
    const RECT bounds = Bounds();
    painter.Fill({0, bounds.bottom - 1, bounds.right, bounds.bottom}, theme.divider);
    return;
  }
  const int edge = at_right_ ? left_ : left_ + width() - 1;
  painter.Fill({edge, 0, edge + 1, height_}, theme.divider);
}
}  // namespace sill
