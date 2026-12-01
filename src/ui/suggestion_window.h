// Where the suggestions are drawn when a page is under them: a page covers what the main window
// draws. It takes no focus, and all its points are those of the main window.
#pragma once

#include <windows.h>

#include <functional>

#include "ui/painter.h"

namespace sill {

class SuggestionWindow {
 public:
  struct Callbacks {
    std::function<void(Painter& painter)> paint;
    std::function<void(POINT point)> moved;  // outside every row when the pointer leaves
    std::function<void(POINT point, bool middle)> clicked;
  };

  explicit SuggestionWindow(Painter& painter) : painter_(painter) {}
  ~SuggestionWindow();
  SuggestionWindow(const SuggestionWindow&) = delete;
  SuggestionWindow& operator=(const SuggestionWindow&) = delete;

  bool Create(HWND owner, HINSTANCE instance, Callbacks callbacks);
  // Over that part of the main window, drawn again.
  void Show(const RECT& box, UINT dpi, const Theme& theme);
  void Hide();

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  POINT InOwner(LPARAM lparam) const;

  Painter& painter_;
  Callbacks callbacks_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  RECT box_{};
  UINT dpi_ = 96;
  Color back_;
  bool visible_ = false;
  bool tracking_ = false;
};

}  // namespace sill
