// The tab column: navigation, window buttons, address, tabs. Or the same as a bar over the page.
// Drawn by the main window; not a window itself.
#pragma once

#include <windows.h>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/bookmarks.h"
#include "core/motion.h"
#include "core/tab_model.h"
#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/icon_cache.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

struct SidebarHit {
  enum class Kind {
    kNone,
    kCaption,
    kMinimize,
    kMaximize,
    kClose,
    kBack,
    kForward,
    kReload,
    kAddress,
    kStar,
    kSite,  // what the site may do, at the left of the address
    kTile,
    kNewTab,
    kHistory,
    kDownloads,
    kBookmarks,
    kSettings,
    kExtensions,
    kMore,  // the menu of the rest, in a bar
    kProfile,
    kSpace,
    kTab,
    kTabSound,
    kTabClose,
  };
  Kind kind = Kind::kNone;
  TabId tab = kNoTab;
  size_t tile = 0;  // of the grid of bookmarks, or the space

  bool operator==(const SidebarHit&) const = default;
};

// Of a set of tabs, at the bottom of the column.
struct SpaceTile {
  const wchar_t* glyph = L"";
  Color tint;  // with no strength for none
  bool active = false;
  std::wstring name;  // for screen readers
};

struct SpaceStrip {
  std::wstring profile;          // its first letter
  std::vector<SpaceTile> tiles;  // none when there is only one
};

class Sidebar {
 public:
  // Which of the navigation buttons do something now.
  struct Navigation {
    bool back = false;
    bool forward = false;
    bool reload = false;
  };

  Sidebar(const TabModel& model, IconCache& icons) : model_(model), icons_(icons) {}

  // Text shown after the address, such as a note that blocking is off.
  void SetAddressNote(std::function<std::wstring(const Tab&)> note) { note_ = std::move(note); }
  void SetNavigation(std::function<Navigation()> navigation) {
    navigation_ = std::move(navigation);
  }
  void SetBookmarks(std::function<const Bookmarks&()> bookmarks) {
    bookmarks_ = std::move(bookmarks);
  }
  void SetSpaces(SpaceStrip spaces) { spaces_ = std::move(spaces); }
  const SpaceStrip& spaces() const { return spaces_; }
  RECT SpaceRect(size_t index) const;
  RECT ProfileRect() const;
  // While a bookmark or a folder is dragged the grid is drawn as it would be. `into` is the folder
  // that a bookmark is over.
  void SetTileDrag(size_t from, size_t to, size_t into) {
    tile_from_ = from;
    tile_to_ = to;
    tile_into_ = into;
  }
  void EndTileDrag() { SetTileDrag(0, 0, kNoBookmark); }
  size_t NearestTile(POINT point, bool folder) const;  // of those of a folder, or of a bookmark
  size_t FolderTileAt(POINT point) const;              // kNoBookmark for none
  RECT FolderRect(const std::wstring& folder) const;   // its tile, empty when it has none
  // What a screen reader sees: every part that a click does something on, in the order of the
  // column. Their kind is a Kind, and for tabs which is the low bits of the tab id.
  std::vector<AccessibleItem> AccessibleItems() const;
  // What a tile of the grid shows: a bookmark, as an index into its items(), or a folder.
  static constexpr size_t kNoBookmark = static_cast<size_t>(-1);
  size_t TileBookmark(size_t tile) const;
  const std::wstring* TileFolder(size_t tile) const;  // nothing for a bookmark
  void SetShown(bool bookmarks) { show_bookmarks_ = bookmarks; }
  void SetDivider(bool divider) { divider_ = divider; }
  void SetEditing(bool editing) { editing_ = editing; }
  // From 0 to 1 while files come in, negative otherwise.
  void SetDownloading(float progress) { downloading_ = progress; }
  void SetLoading(TabId id, bool loading);
  void SetLayout(int height, UINT dpi);
  int width() const { return Scale(width_, dpi_); }
  // Where its left edge is, and how wide it is in device-independent pixels.
  void SetPlace(int left, int width, bool at_right) {
    left_ = left;
    width_ = width;
    at_right_ = at_right;
    bar_ = 0;
  }
  // A bar over a window that is so many pixels wide.
  void SetBar(int width) {
    left_ = 0;
    bar_ = width;
  }
  bool is_bar() const { return bar_ > 0; }
  // How wide a text is, in pixels, for the bookmarks of the bar.
  void SetMeasure(std::function<int(const std::wstring& text)> measure) {
    measure_ = std::move(measure);
  }
  RECT Bounds() const;
  int LeastWidth() const;  // of the window, for what stands in a bar; 0 for a column

  void Paint(Painter& painter, const Theme& theme, bool maximized) const;
  SidebarHit HitTest(POINT point) const;  // client coordinates

  RECT AddressRect() const;
  RECT SiteRect() const;  // the button of the site, in the address
  RECT MoreRect() const;  // of the menu of the rest
  RECT FooterRect(int from_left) const;

  // Where things should be changed: the model, the hover or the scroll. Without motion everything
  // is there at once.
  void Sync(bool motion);
  // Lets time pass. True while something still moves.
  bool Step(float seconds);
  bool only_rings() const { return only_rings_; }  // of the loading, and nothing else moves

  bool SetHover(SidebarHit hit);  // true when a repaint is needed
  // A bookmark or the star gives way under the pointer, and comes back when let go.
  void Press(SidebarHit hit, bool motion);
  bool Release();                // true when something goes back
  bool Scroll(int wheel_delta);  // true when a repaint is needed
  void RevealActive();

  // Along the tabs: how far from the top, or from the left in a bar.
  int Along(POINT point) const { return static_cast<int>(is_bar() ? point.x : point.y); }
  // While a tab is dragged its row follows the pointer.
  int RowStart(TabId id) const;
  void SetDrag(TabId id, int start);  // kNoTab ends it
  size_t DropIndex() const;           // where the dragged row would land

 private:
  struct Row {
    Tab tab;  // kept to draw the row while it leaves
    Tween y;
    Fade presence;
    Fade hover;
    float loading_seconds = -1;  // negative when the page is not loading
  };
  struct RowLook {
    float start = 0;  // along the tabs
    float presence = 1;
    float hover = 0;
    bool active = false;
    bool loading = false;
  };
  static constexpr size_t kKinds = static_cast<size_t>(SidebarHit::Kind::kTabClose) + 1;

  int SpaceColumns() const;
  int StripHeight() const;  // with the gap over it, 0 when there is none
  void PaintSpaces(Painter& painter, const Theme& theme) const;
  RECT NavigationRect(int from_left) const;
  RECT StarRect() const;  // in the address
  bool HasStar() const;
  RECT CaptionButtonRect(int from_right) const;
  RECT FooterSlot(int place) const;  // where a button of the footer can stand
  const Bookmarks& Marks() const;
  size_t LooseTiles() const;  // of bookmarks outside folders; the folders come after them
  int TileColumns() const;
  size_t TileCount() const;
  int GridHeight() const;  // with the gap under it, 0 when there is none
  RECT TileRect(size_t index) const;
  void PaintTiles(Painter& painter, const Theme& theme) const;
  RECT ListRect() const;
  RECT RowRect(size_t index) const;  // one past the last tab is the new-tab row
  RECT RowCloseRect(const RECT& row) const;
  RECT RowSoundRect(const RECT& row) const;
  RECT NewTabRect() const;
  RECT ShownRow(float start) const;  // as wide as the rows are now
  bool IsInList(float start) const;
  int Right() const { return is_bar() ? bar_ : left_ + width(); }
  int ListLength() const;
  void ArrangeTiles();
  std::wstring TileText(size_t tile) const;
  int RowPitch() const;
  int MaxScroll() const;
  float Radius() const { return static_cast<float>(Scale(metrics::kRadius, dpi_)); }
  bool ActiveIsBlank() const;
  float ShownStart(float content) const;
  float HoverOf(SidebarHit::Kind kind) const { return hovers_[static_cast<size_t>(kind)].value(); }
  void PaintCaption(Painter& painter, const Theme& theme, bool maximized) const;
  void PaintButton(Painter& painter, const Theme& theme, SidebarHit::Kind kind,
                   const wchar_t* glyph, const RECT& rect, bool enabled) const;
  void PaintAddress(Painter& painter, const Theme& theme) const;
  void PaintFooter(Painter& painter, const Theme& theme) const;
  void PaintNewTab(Painter& painter, const Theme& theme) const;
  void PaintRow(Painter& painter, const Theme& theme, const Tab& tab, const RowLook& look) const;
  float CardAt() const;  // along the tabs
  void PaintCard(Painter& painter, const Theme& theme, const RECT& rect) const;
  void PaintDividers(Painter& painter, const Theme& theme) const;
  // How big what was pressed is drawn: less while held.
  float PressScale(SidebarHit::Kind kind, size_t tile, float depth) const;
  void PaintIcon(Painter& painter, const Theme& theme, const std::wstring& url, const RECT& rect,
                 float opacity) const;

  const TabModel& model_;
  IconCache& icons_;
  std::function<std::wstring(const Tab&)> note_;
  std::function<Navigation()> navigation_;
  std::function<const Bookmarks&()> bookmarks_;
  std::function<int(const std::wstring& text)> measure_;
  SpaceStrip spaces_;
  std::map<std::wstring, int> text_widths_;  // of the bookmarks, at this density
  std::vector<RECT> bar_tiles_;              // of the bar: those outside folders, then the folders
  size_t bar_loose_ = 0;
  int bar_ = 0;  // how wide the bar is, 0 for a column
  size_t tile_from_ = 0;
  size_t tile_to_ = 0;
  size_t tile_into_ = kNoBookmark;
  UINT dpi_ = 96;
  int left_ = 0;
  int width_ = 232;
  bool at_right_ = false;
  bool divider_ = true;
  bool show_bookmarks_ = true;
  int height_ = 0;
  int scroll_ = 0;
  float downloading_ = -1;
  bool editing_ = false;  // the field stands in the address row
  SidebarHit hover_;
  TabId drag_ = kNoTab;
  int drag_start_ = 0;

  // What is on screen, on its way to where it should be. Places are from the start of the list.
  std::map<TabId, Row> rows_;
  std::vector<Row> leaving_;
  Tween selection_;
  TabId card_tab_ = kNoTab;  // that the card was last aimed at
  Tween shown_scroll_;
  Tween new_tab_;
  Tween pitch_;  // of the tabs in a bar, which make room for each other
  std::array<Fade, kKinds> hovers_;
  HoverFades tiles_lit_;  // by kind and place, as there are several of a kind
  float TileLit(SidebarHit::Kind kind, size_t tile) const { return tiles_lit_.Of(Key(kind, tile)); }
  static uint64_t Key(SidebarHit::Kind kind, size_t tile) {
    return static_cast<uint64_t>(kind) << 32 | tile;
  }
  SidebarHit pressed_;
  bool held_ = false;
  Tween press_;     // how far in, in hundredths
  float turn_ = 0;  // of the loading rings
  bool only_rings_ = false;
};

}  // namespace sill