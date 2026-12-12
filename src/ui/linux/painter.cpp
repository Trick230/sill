#include "ui/linux/painter.h"

#include <cairo.h>
#include <fontconfig/fontconfig.h>
#include <glib-object.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "core/utf.h"
#include "platform/file.h"

namespace sill {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr char kFamily[] = "Nunito";

void SetSource(cairo_t* target, Color color) {
  cairo_set_source_rgba(target, color.r / 255.0, color.g / 255.0, color.b / 255.0, color.a / 255.0);
}

void RoundPath(cairo_t* target, double left, double top, double right, double bottom,
               double radius) {
  if (right <= left || bottom <= top) return;  // nothing to draw, and no valid radius
  radius = std::clamp(radius, 0.0, std::min(right - left, bottom - top) / 2);
  cairo_new_sub_path(target);
  cairo_arc(target, right - radius, top + radius, radius, -kPi / 2, 0);
  cairo_arc(target, right - radius, bottom - radius, radius, 0, kPi / 2);
  cairo_arc(target, left + radius, bottom - radius, radius, kPi / 2, kPi);
  cairo_arc(target, left + radius, top + radius, radius, kPi, kPi * 3 / 2);
  cairo_close_path(target);
}

bool IsHighSurrogate(wchar_t c) { return c >= 0xD800 && c <= 0xDBFF; }
bool IsLowSurrogate(wchar_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

}  // namespace

TextLine::~TextLine() {
  if (layout_) g_object_unref(layout_);
}

TextLine::TextLine(TextLine&& other) noexcept
    : width(other.width),
      height(other.height),
      layout_(std::exchange(other.layout_, nullptr)),
      text_(std::move(other.text_)) {}

TextLine& TextLine::operator=(TextLine&& other) noexcept {
  if (this == &other) return *this;
  if (layout_) g_object_unref(layout_);
  width = other.width;
  height = other.height;
  layout_ = std::exchange(other.layout_, nullptr);
  text_ = std::move(other.text_);
  return *this;
}

float TextLine::XOf(size_t units) const {
  if (!layout_) return 0;
  units = std::min(units, text_.size());
  // Never inside a surrogate pair: its UTF-8 is one character.
  if (units > 0 && units < text_.size() && IsHighSurrogate(text_[units - 1]) &&
      IsLowSurrogate(text_[units])) {
    --units;
  }
  PangoRectangle position{};
  pango_layout_index_to_pos(
      layout_, static_cast<int>(Utf8Size(std::wstring_view(text_).substr(0, units))), &position);
  return static_cast<float>(position.x) / PANGO_SCALE;
}

size_t TextLine::IndexAt(float x) const {
  if (!layout_ || x <= 0) return 0;
  if (x >= width) return text_.size();
  int index = 0;
  int trailing = 0;
  // Pango already picks the nearer edge of the character: `trailing` is 0 or its whole length.
  pango_layout_xy_to_index(layout_, static_cast<int>(x * PANGO_SCALE), 0, &index, &trailing);
  const char* const base = pango_layout_get_text(layout_);
  if (trailing > 0) {
    index = static_cast<int>(g_utf8_offset_to_pointer(base + index, trailing) - base);
  }
  return UnitsIn(text_, static_cast<size_t>(index));
}

Painter::~Painter() {
  if (context_) g_object_unref(context_);
}

void Painter::LoadFont() {
  const std::string executable = ToUtf8(ExecutablePath());
  const size_t slash = executable.find_last_of('/');
  const std::string file =
      (slash == std::string::npos ? std::string(".") : executable.substr(0, slash)) + "/Nunito.ttf";
  // The font map reads the configuration when it is made, which is at the first Line.
  family_ = FcConfigAppFontAddFile(nullptr, reinterpret_cast<const FcChar8*>(file.c_str()))
                ? kFamily
                : "sans-serif";
}

PangoContext* Painter::Context() {
  if (!context_) {
    context_ = pango_font_map_create_context(pango_cairo_font_map_get_default());
    // Grayscale, and sizes that do not snap to whole pixels, so the caret follows the text exactly.
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);
    pango_cairo_context_set_font_options(context_, options);
    cairo_font_options_destroy(options);
  }
  return context_;
}

void Painter::Clear(Color color) {
  if (!target_) return;
  cairo_save(target_);
  cairo_set_operator(target_, CAIRO_OPERATOR_SOURCE);
  SetSource(target_, color);
  cairo_paint(target_);
  cairo_restore(target_);
}

void Painter::FillRound(const Rect& rect, float radius, Color color) {
  FillRoundF(static_cast<float>(rect.left), static_cast<float>(rect.top),
             static_cast<float>(rect.right), static_cast<float>(rect.bottom), radius, color);
}

void Painter::FillRoundF(float left, float top, float right, float bottom, float radius,
                         Color color) {
  if (!target_) return;
  RoundPath(target_, left, top, right, bottom, radius);
  SetSource(target_, color);
  cairo_fill(target_);
}

void Painter::StrokeRound(const Rect& rect, float radius, Color color, float line) {
  if (!target_) return;
  const double half = line / 2.0;
  RoundPath(target_, rect.left + half, rect.top + half, rect.right - half, rect.bottom - half,
            radius - half);
  SetSource(target_, color);
  cairo_set_line_width(target_, line);
  cairo_stroke(target_);
}

void Painter::PushClip(const Rect& rect) {
  if (!target_) return;
  cairo_save(target_);
  cairo_rectangle(target_, rect.left, rect.top, rect.width(), rect.height());
  cairo_clip(target_);
}

void Painter::PopClip() {
  if (target_) cairo_restore(target_);
}

TextLine Painter::Line(std::wstring_view text, float size_px) {
  TextLine line;
  line.text_ = text;
  const std::string utf8 = ToUtf8(text);
  line.layout_ = pango_layout_new(Context());
  pango_layout_set_single_paragraph_mode(line.layout_, TRUE);
  PangoFontDescription* font = pango_font_description_new();
  pango_font_description_set_family(font, family_);
  pango_font_description_set_weight(font, PANGO_WEIGHT_MEDIUM);
  pango_font_description_set_absolute_size(font, static_cast<double>(size_px) * PANGO_SCALE);
  pango_layout_set_font_description(line.layout_, font);
  pango_font_description_free(font);
  pango_layout_set_text(line.layout_, utf8.data(), static_cast<int>(utf8.size()));
  PangoRectangle logical{};
  pango_layout_get_extents(line.layout_, nullptr, &logical);
  line.width = static_cast<float>(logical.width) / PANGO_SCALE;
  line.height = static_cast<float>(logical.height) / PANGO_SCALE;
  return line;
}

void Painter::DrawLine(const TextLine& line, float x, float middle, Color color) {
  if (!target_ || !line.layout_) return;
  SetSource(target_, color);
  // A whole pixel in y keeps the letters sharp.
  cairo_move_to(target_, x, std::round(middle - line.height / 2));
  pango_cairo_show_layout(target_, line.layout_);
}

}  // namespace sill
