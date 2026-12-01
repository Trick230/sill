#include "ui/problem_view.h"

#include <algorithm>
#include <cmath>

namespace sill {
namespace {

constexpr uint64_t kFreshMs = 500;  // too soon to have been meant for it
constexpr wchar_t kGlyphWarning[] = L"\uE7BA";
constexpr wchar_t kGlyphOther[] = L"\uE783";

// Device-independent pixels.
constexpr int kWidth = 460;
constexpr int kSide = 24;
constexpr int kGlyph = 40;
constexpr int kTitle = 34;
constexpr int kGap = 10;
constexpr int kButton = 36;
constexpr int kButtonLead = 20;

}  // namespace

void ProblemView::Set(const PageProblem* problem, bool can_leave) {
  const bool same = problem && problem->title == problem_.title && problem->text == problem_.text;
  if (!same) set_at_ = GetTickCount64();
  problem_ = problem ? *problem : PageProblem{};
  can_leave_ = can_leave;
  if (!problem) {
    main_ = second_ = {};
    hover_ = Button::kNone;
    fades_.Clear();
  }
}

void ProblemView::SetLayout(const RECT& page, UINT dpi) {
  page_ = page;
  dpi_ = dpi;
}

ProblemView::Button ProblemView::HitTest(POINT point) const {
  if (GetTickCount64() - set_at_ < kFreshMs) return Button::kNone;
  if (PtInRect(&main_, point)) return Button::kMain;
  if (PtInRect(&second_, point)) return Button::kSecond;
  return Button::kNone;
}

bool ProblemView::SetHover(POINT point, bool motion) {
  const Button button = HitTest(point);
  if (button == hover_) return false;
  hover_ = button;
  fades_.Aim(static_cast<uint64_t>(button), motion);
  return true;
}

void ProblemView::Paint(Painter& painter, const Theme& theme) {
  main_ = second_ = {};
  if (problem_.title.empty()) return;
  const int width = std::min(S(kWidth), static_cast<int>(page_.right - page_.left) - 2 * S(kSide));
  if (width <= 0) return;
  const TextLine text =
      painter.Block(problem_.text, TextStyle::kMessage, dpi_, static_cast<float>(width));
  const int text_height = static_cast<int>(std::ceil(text.height));
  const int height = S(kGlyph + kTitle + 3 * kGap + kButton) + text_height;
  const int left = static_cast<int>(page_.left + page_.right) / 2 - width / 2;
  int top = std::max(static_cast<int>(page_.top + page_.bottom) / 2 - height * 3 / 5,
                     static_cast<int>(page_.top) + S(kSide));
  painter.Text(problem_.certificate ? kGlyphWarning : kGlyphOther,
               {left, top, left + S(kGlyph), top + S(kGlyph)}, TextStyle::kGlyph, theme.text_muted,
               TextAlign::kLeft);
  top += S(kGlyph);
  painter.Text(problem_.title, {left, top, left + width, top + S(kTitle)}, TextStyle::kTitle,
               theme.text, TextAlign::kLeft);
  top += S(kTitle + kGap / 2);
  painter.DrawLine(text, static_cast<float>(left), static_cast<float>(top) + text.height / 2,
                   theme.text_muted);
  top += text_height + S(2 * kGap);
  const auto radius = static_cast<float>(S(metrics::kButtonRadius));
  const auto button = [&](const wchar_t* label, int x) {
    const int wide =
        static_cast<int>(std::ceil(painter.Line(label, TextStyle::kBody, dpi_).width)) +
        2 * S(kButtonLead);
    return RECT{x, top, x + wide, top + S(kButton)};
  };
  const wchar_t* main = leaves() ? L"Go back" : L"Try again";
  main_ = button(main, left);
  const auto lit = [this](Button which) { return fades_.Of(static_cast<uint64_t>(which)); };
  painter.FillRound(main_, radius, Faded(theme.text, 1 - 0.15f * lit(Button::kMain)));
  painter.Text(main, main_, TextStyle::kBody, Color(theme.solid), TextAlign::kCenter);
  if (!problem_.can_continue) return;
  constexpr wchar_t kContinue[] = L"Continue anyway (not safe)";
  second_ = button(kContinue, static_cast<int>(main_.right) + S(kGap));
  if (lit(Button::kSecond) > 0) {
    painter.FillRound(second_, radius, Faded(theme.hover, lit(Button::kSecond)));
  }
  painter.Text(kContinue, second_, TextStyle::kBody,
               hover_ == Button::kSecond ? theme.text : theme.text_muted, TextAlign::kCenter);
}

}  // namespace sill
