// A short text over the page that cannot be clicked: the address of a link, or the zoom.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class Tip {
 public:
  explicit Tip(Painter& painter) : painter_(painter) {}
  ~Tip();
  Tip(const Tip&) = delete;
  Tip& operator=(const Tip&) = delete;

  // One that can be clicked is a button.
  bool Create(HWND owner, HINSTANCE instance, std::function<void()> clicked = nullptr);
  // `corner` is of the screen: the bottom left, or with `at_top` the top right. Goes by itself
  // after a while when `milliseconds` is not 0.
  void Show(std::wstring text, POINT corner, bool at_top, int max_width, UINT dpi,
            const Theme& theme, UINT milliseconds);
  void Hide();
  bool visible() const { return visible_; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  void Paint();

  Painter& painter_;
  HWND hwnd_ = nullptr;
  std::wstring text_;
  std::function<void()> clicked_;
  bool lit_ = false;
  Theme theme_;
  UINT dpi_ = 96;
  bool visible_ = false;
  int alpha_ = 255;
};

}  // namespace sill
