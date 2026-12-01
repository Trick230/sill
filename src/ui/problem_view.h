// What stands in the place of a page that could not be shown.
#pragma once

#include <windows.h>

#include "core/page_problem.h"
#include "ui/hover_fades.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class ProblemView {
 public:
  enum class Button { kNone, kMain, kSecond };

  // With `can_leave` the main button of a certificate goes back.
  void Set(const PageProblem* problem, bool can_leave);
  void SetLayout(const RECT& page, UINT dpi);
  void Paint(Painter& painter, const Theme& theme);
  bool SetHover(POINT point, bool motion);  // true when it changed
  bool Step(float seconds) { return fades_.Step(seconds); }
  Button HitTest(POINT point) const;
  bool leaves() const { return problem_.certificate && can_leave_; }

 private:
  int S(int size) const { return Scale(size, dpi_); }

  PageProblem problem_;
  bool can_leave_ = false;
  uint64_t set_at_ = 0;
  RECT page_{};
  UINT dpi_ = 96;
  RECT main_{};
  RECT second_{};
  Button hover_ = Button::kNone;
  HoverFades fades_;
};

}  // namespace sill
