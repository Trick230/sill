// A small card with a list, beside the button that opened it. A window of its own, since the pages
// cover everything that the main one draws.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/icon_cache.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

struct PopoverItem {
  std::wstring text{};
  std::wstring detail{};     // under the text
  std::wstring icon_url{};   // of the site whose icon stands before it
  std::wstring side{};       // the glyph of the button at the right, or nothing for none
  std::wstring side_name{};  // what a screen reader calls that button
  float progress = -1;       // from 0 to 1, negative for none
  std::wstring glyph{};      // stands before it in place of the icon of a site
  int toggle = -1;           // a switch at the right, 0 off and 1 on, that a click turns; -1 none
  bool plain = false;        // only says something: no click does anything
};

struct PopoverPage {
  std::wstring title;
  std::wstring empty;  // said when there are no items
  std::wstring all;    // the row at the end, which leads to the whole list
  std::vector<PopoverItem> items;
  // The items can be dragged into another order and have a menu. The card is then slimmer, and the
  // row at the end only there when they do not all fit.
  bool movable = false;
};

class Popover {
 public:
  enum class Part { kNone, kItem, kSide, kAll };
  struct Place {
    POINT corner{};         // of the screen: the bottom left, or the bottom right
    bool at_right = false;  // the corner is the right one
    bool below = false;     // and the upper one: the card hangs from it
    int room = 0;           // for its height, in pixels
    UINT dpi = 96;
  };

  Popover(Painter& painter, IconCache& icons) : painter_(painter), icons_(icons) {}
  ~Popover();
  Popover(const Popover&) = delete;
  Popover& operator=(const Popover&) = delete;

  bool Create(HWND owner, HINSTANCE instance);
  void SetClicked(std::function<void(Part part, size_t index)> clicked) {
    clicked_ = std::move(clicked);
  }
  // Of the items of a page where they are movable: one dragged to the place of another, and the
  // menu of one, at a point of the screen.
  void SetMoved(std::function<void(size_t from, size_t to)> moved) { moved_ = std::move(moved); }
  void SetMenu(std::function<void(size_t index, POINT point)> menu) { menu_ = std::move(menu); }

  // A brief one takes no focus and goes away by itself.
  void Show(PopoverPage page, const Place& place, const Theme& theme, bool brief, bool motion);
  void Update(PopoverPage page);  // stays where it is
  void Hide(bool focus_owner = true);
  bool visible() const { return visible_; }
  bool brief() const { return brief_; }
  // True when one that had the focus has just gone, as it does before a click on its own button is
  // known of.
  bool JustHidden() const;

 private:
  static constexpr size_t kNone = static_cast<size_t>(-1);

  struct Hit {
    Part part = Part::kNone;
    size_t index = 0;
    bool operator==(const Hit&) const = default;
  };

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  bool OnKey(UINT key);
  void OnTimer(UINT_PTR timer);
  void Arrange(UINT flags);
  void Paint();
  void PaintItem(size_t index);
  bool DragTo(POINT point);  // false when no item is held
  void EndDrag(bool keep);
  void MoveItem(size_t from, size_t to);
  void Slide();  // the items to their places
  void OnSlide();
  void OnContextMenu(POINT point);
  bool HasAll() const;       // the row at the end
  size_t ItemCount() const;  // that there is room for
  int Height() const;
  int Row() const;
  int Header() const;  // not scaled
  int Right() const;   // where the items end
  void MeasureWidth();
  RECT ItemRect(size_t index) const;
  RECT SideRect(size_t index) const;
  RECT AllRect() const;
  Hit HitTest(POINT point) const;
  void SetHover(Hit hit);
  void Click(Hit hit);
  std::vector<AccessibleItem> AccessibleItems() const;
  void InvokeAccessible(const AccessibleItem& item);
  int S(int size) const { return Scale(size, place_.dpi); }

  Painter& painter_;
  IconCache& icons_;
  std::function<void(Part part, size_t index)> clicked_;
  std::function<void(size_t from, size_t to)> moved_;
  std::function<void(size_t index, POINT point)> menu_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  PopoverPage page_;
  Place place_;
  Theme theme_;
  Hit hover_;
  Hit pressed_;
  POINT pressed_at_{};
  bool dragging_ = false;  // the pressed item, which stands at drag_to_ meanwhile
  size_t drag_to_ = 0;
  size_t raised_ = kNone;       // drawn above the others: the dragged one, until it is in its place
  std::vector<float> offsets_;  // of the items from their places, in pixels; none before a drag
  LONGLONG slide_tick_ = 0;
  int width_ = 0;
  bool visible_ = false;
  bool brief_ = false;
  bool pointer_inside_ = false;
  bool motion_ = false;
  int alpha_ = 255;
  HoverFades fades_;
  LONGLONG tick_ = 0;  // of the last step of the fades
  uint64_t hidden_at_ = 0;
  uint64_t side_at_ = 0;  // of the last click on a button of an item
  std::unique_ptr<Accessible> accessible_;
};

}  // namespace sill
