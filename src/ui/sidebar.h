// The tab column: window buttons, address row, tabs. Drawn by the main window; not a window itself.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "core/tab_model.h"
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
  explicit Sidebar(const TabModel& model) : model_(model) {}

  // Text shown after the address, such as a note that blocking is off.
  void SetAddressNote(std::function<std::wstring(const Tab&)> note) { note_ = std::move(note); }
  void SetLayout(int height, UINT dpi);
  int width() const { return Scale(metrics::kSidebarWidth, dpi_); }

  void Paint(Painter& painter, const Theme& theme, bool maximized) const;
  SidebarHit HitTest(POINT point) const;  // client coordinates

  bool SetHover(SidebarHit hit);  // true when a repaint is needed
  bool Scroll(int wheel_delta);   // true when a repaint is needed
  void RevealActive();

 private:
  RECT AddressRect() const;
  RECT NewTabRect() const;
  RECT ListRect() const;
  RECT RowRect(size_t index) const;
  RECT RowCloseRect(const RECT& row) const;
  RECT CaptionButtonRect(int from_right) const;
  int RowPitch() const;
  int MaxScroll() const;
  void PaintCaption(Painter& painter, const Theme& theme, bool maximized) const;
  void PaintRow(Painter& painter, const Theme& theme, size_t index) const;

  const TabModel& model_;
  std::function<std::wstring(const Tab&)> note_;
  UINT dpi_ = 96;
  int height_ = 0;
  int scroll_ = 0;
  SidebarHit hover_;
};

}  // namespace sill
