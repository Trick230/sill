// A menu drawn by Sill, for its own things and for those of the pages. Its windows are above
// everything else of the program, as a menu of Windows is.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "core/menu_item.h"
#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class Menu {
 public:
  using Done = std::function<void(std::optional<int> chosen)>;

  explicit Menu(Painter& painter) : painter_(painter) {}
  ~Menu();
  Menu(const Menu&) = delete;
  Menu& operator=(const Menu&) = delete;

  bool Create(HWND owner, HINSTANCE instance) { return CreateAs(owner, instance, nullptr); }

  // At a point of the screen. `done` is called once, when it goes.
  void Show(std::vector<MenuItem> items, POINT point, UINT dpi, const Theme& theme, bool motion,
            Done done);
  // Under a control, which is on the screen: as wide as it, and from the row that is checked.
  void ShowList(std::vector<MenuItem> items, const RECT& control, UINT dpi, const Theme& theme,
                bool motion, Done done);
  // A key that a page gave up, with the name pages have for it.
  void OnPageKey(const std::wstring& key);
  void Hide() { Finish(std::nullopt); }
  // The focus stays where it was: the keys come from there. True when the key was for the menu.
  bool OnOwnerKey(UINT key);
  void OnOwnerInactive(HWND next);
  bool visible() const { return visible_; }

 private:
  static constexpr size_t kNone = static_cast<size_t>(-1);

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  bool CreateAs(HWND owner, HINSTANCE instance, Menu* parent);
  Menu& Root() { return parent_ ? parent_->Root() : *this; }
  void Open(std::vector<MenuItem> items, const RECT& beside, bool is_child);
  void ShowAt(int left, int top, int height);
  void Close();  // this one and what it opened
  void Finish(std::optional<int> chosen, bool focus_owner = true);
  // While it is open, a click elsewhere is noticed, also one in a page.
  void OnMouseElsewhere(HRAWINPUT input);
  bool Contains(POINT point) const;  // of the screen; this one or what it opened
  void OpenChild(size_t index, bool by_key);
  bool OnKey(UINT key);
  void Step(int step);
  void Choose(size_t index);
  void SetHover(size_t index);
  void Reveal(size_t index);
  void Type(wchar_t c);
  int FullHeight() const;
  void OnTimer(UINT_PTR timer);
  void Paint();
  void PaintRow(size_t index);
  int RowHeight(size_t index) const;
  int Width() const;
  int Height() const;
  RECT RowRect(size_t index) const;
  size_t RowAt(POINT point) const;
  bool IsChoice(size_t index) const;
  std::vector<AccessibleItem> AccessibleItems() const;

 public:
  // For what gives something away: a second click that was meant for the page does not choose.
  void ArmLater();

 private:
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  Menu* parent_ = nullptr;
  std::unique_ptr<Menu> child_;  // made at the first submenu, and kept
  size_t child_row_ = kNone;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  HINSTANCE instance_ = nullptr;
  std::vector<MenuItem> items_;
  Done done_;
  Theme theme_;
  UINT dpi_ = 96;
  int width_ = 0;
  size_t hover_ = kNone;
  bool list_ = false;
  int min_width_ = 0;
  int room_ = 0;  // for its height, 0 for as much as it needs
  int scroll_ = 0;
  std::wstring typed_;  // to find a row
  uint64_t typed_at_ = 0;
  bool visible_ = false;
  bool motion_ = false;
  bool tracking_ = false;
  bool pressed_ = false;  // in here: the button that opened it may still be down
  int alpha_ = 255;
  HoverFades fades_;
  LONGLONG tick_ = 0;      // of the last step of the fades
  uint64_t armed_at_ = 0;  // presses of the mouse count from then on
  std::unique_ptr<Accessible> accessible_;
};

}  // namespace sill
