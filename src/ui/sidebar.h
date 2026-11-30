// The tab column: window buttons, address, tabs. Drawn by the main window; not a window itself.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "core/tab_model.h"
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
    kAddress,
    kNewTab,
    kTab,
    kTabClose,
  };
  Kind kind = Kind::kNone;
  TabId tab = kNoTab;

  bool operator==(const SidebarHit&) const = default;
};

class Sidebar {
 public:
  Sidebar(const TabModel& model, IconCache& icons) : model_(model), icons_(icons) {}

  // Text shown after the address, such as a note that blocking is off.
  void SetAddressNote(std::function<std::wstring(const Tab&)> note) { note_ = std::move(note); }
  void SetLayout(int height, UINT dpi);
  int width() const { return Scale(metrics::kSidebarWidth, dpi_); }

  void Paint(Painter& painter, const Theme& theme, bool maximized) const;
  SidebarHit HitTest(POINT point) const;  // client coordinates

  bool SetHover(SidebarHit hit);  // true when a repaint is needed
  bool Scroll(int wheel_delta);   // true when a repaint is needed
  void RevealActive();

  // While a tab is dragged its row follows the pointer.
  int RowTop(TabId id) const;
  void SetDrag(TabId id, int row_top);  // kNoTab ends it
  size_t DropIndex() const;             // where the dragged row would land

 private:
  RECT AddressRect() const;
  RECT NewTabRect() const;
  RECT ListRect() const;
  RECT RowRect(size_t index) const;
  RECT RowCloseRect(const RECT& row) const;
  RECT CaptionButtonRect(int from_right) const;
  int RowPitch() const;
  int MaxScroll() const;
  float Radius() const { return static_cast<float>(Scale(metrics::kRadius, dpi_)); }
  bool ActiveIsBlank() const;
  void PaintCaption(Painter& painter, const Theme& theme, bool maximized) const;
  void PaintAddress(Painter& painter, const Theme& theme) const;
  void PaintRow(Painter& painter, const Theme& theme, size_t index, const RECT& row) const;
  void PaintIcon(Painter& painter, const Theme& theme, const Tab& tab, const RECT& rect) const;

  const TabModel& model_;
  IconCache& icons_;
  std::function<std::wstring(const Tab&)> note_;
  UINT dpi_ = 96;
  int height_ = 0;
  int scroll_ = 0;
  SidebarHit hover_;
  TabId drag_ = kNoTab;
  int drag_top_ = 0;
};

}  // namespace sill
