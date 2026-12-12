// What the Linux interface draws with: Cairo for shapes, Pango for text. The window gives it the
// Cairo context of each paint.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "core/geometry.h"
#include "ui/linux/theme.h"

typedef struct _cairo cairo_t;
typedef struct _PangoLayout PangoLayout;
typedef struct _PangoContext PangoContext;

namespace sill {

class Painter;

// One line of text, laid out. Positions are UTF-16 units of the text it was made from.
class TextLine {
 public:
  TextLine() = default;
  ~TextLine();
  TextLine(TextLine&& other) noexcept;
  TextLine& operator=(TextLine&& other) noexcept;
  TextLine(const TextLine&) = delete;
  TextLine& operator=(const TextLine&) = delete;

  bool valid() const { return layout_ != nullptr; }
  // The distance from the start of the line to the edge before that unit.
  float XOf(size_t units) const;
  // The unit at the edge nearest to `x`.
  size_t IndexAt(float x) const;

  float width = 0;
  float height = 0;

 private:
  friend class Painter;

  PangoLayout* layout_ = nullptr;
  std::wstring text_;
};

class Painter {
 public:
  Painter() = default;
  ~Painter();
  Painter(const Painter&) = delete;
  Painter& operator=(const Painter&) = delete;

  // Makes Nunito, beside the executable, known to the text; without it the text is sans-serif.
  // Before the first Line.
  void LoadFont();

  // The context of one paint, until End.
  void Begin(cairo_t* target) { target_ = target; }
  void End() { target_ = nullptr; }

  void Clear(Color color);
  void FillRound(const Rect& rect, float radius, Color color);
  void FillRoundF(float left, float top, float right, float bottom, float radius, Color color);
  // Inside the rectangle.
  void StrokeRound(const Rect& rect, float radius, Color color, float line = 1);
  void PushClip(const Rect& rect);
  void PopClip();

  // `size_px` is the height of the em in pixels.
  TextLine Line(std::wstring_view text, float size_px);
  // The line is centred vertically on `middle`.
  void DrawLine(const TextLine& line, float x, float middle, Color color);

 private:
  PangoContext* Context();

  cairo_t* target_ = nullptr;
  PangoContext* context_ = nullptr;
  const char* family_ = "sans-serif";
};

}  // namespace sill
