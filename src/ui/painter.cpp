#include "ui/painter.h"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <iterator>

#include "ui/vector_icons.h"

namespace sill {
namespace {

D2D1_RECT_F ToRect(const RECT& r) {
  return D2D1::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                     static_cast<float>(r.right), static_cast<float>(r.bottom));
}

D2D1_COLOR_F ToColor(Color c) {
  return D2D1::ColorF(static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f,
                      static_cast<float>(c.b) / 255.0f, static_cast<float>(c.a) / 255.0f);
}

// An SVG path of lines and curves, as the icons have them. False for what it does not know.
bool ReadPath(const char* path, ID2D1GeometrySink* sink) {
  const char* at = path;
  const char* const end = path + std::strlen(path);
  const auto skip = [&] {
    while (at < end && (std::isspace(static_cast<unsigned char>(*at)) || *at == ',')) ++at;
  };
  const auto number = [&](float& value) {
    skip();
    const auto [next, error] = std::from_chars(at, end, value);
    if (error != std::errc()) return false;
    at = next;
    return true;
  };
  D2D1_POINT_2F now{};
  D2D1_POINT_2F start{};
  D2D1_POINT_2F control{};  // the last of a curve, for the smooth ones after it
  char command = 0;
  char last = 0;
  bool open = false;
  while (true) {
    skip();
    if (at >= end) break;
    if (std::isalpha(static_cast<unsigned char>(*at))) command = *at++;
    if (command == 0) return false;
    const bool relative = std::islower(static_cast<unsigned char>(command)) != 0;
    const auto point = [&](D2D1_POINT_2F& p) {
      if (!number(p.x) || !number(p.y)) return false;
      if (relative) p.x += now.x, p.y += now.y;
      return true;
    };
    const char kind = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
    D2D1_POINT_2F to{};
    switch (kind) {
      case 'M':
        if (!point(to)) return false;
        if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->BeginFigure(to, D2D1_FIGURE_BEGIN_FILLED);
        open = true;
        now = start = to;
        command = relative ? 'l' : 'L';  // more points after it are lines
        break;
      case 'L':
        if (!point(to)) return false;
        sink->AddLine(to);
        now = to;
        break;
      case 'H':
        if (!number(to.x)) return false;
        to = {relative ? now.x + to.x : to.x, now.y};
        sink->AddLine(to);
        now = to;
        break;
      case 'V':
        if (!number(to.y)) return false;
        to = {now.x, relative ? now.y + to.y : to.y};
        sink->AddLine(to);
        now = to;
        break;
      case 'Q':
      case 'T': {
        D2D1_POINT_2F middle{};
        if (kind == 'Q') {
          if (!point(middle)) return false;
        } else {
          const bool smooth = last == 'Q' || last == 'T';
          middle = smooth ? D2D1::Point2F(2 * now.x - control.x, 2 * now.y - control.y) : now;
        }
        if (!point(to)) return false;
        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(middle, to));
        control = middle;
        now = to;
        break;
      }
      case 'C':
      case 'S': {
        D2D1_POINT_2F first{};
        D2D1_POINT_2F second{};
        if (kind == 'C') {
          if (!point(first)) return false;
        } else {
          const bool smooth = last == 'C' || last == 'S';
          first = smooth ? D2D1::Point2F(2 * now.x - control.x, 2 * now.y - control.y) : now;
        }
        if (!point(second) || !point(to)) return false;
        sink->AddBezier(D2D1::BezierSegment(first, second, to));
        control = second;
        now = to;
        break;
      }
      case 'Z':
        if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        open = false;
        now = start;
        command = 0;
        break;
      default:
        return false;
    }
    last = kind;
  }
  if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
  return true;
}
}  // namespace

bool Painter::Create(HINSTANCE instance) {
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                               reinterpret_cast<void**>(d2d_.Out()))) ||
      FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                 reinterpret_cast<IUnknown**>(dwrite_.Out())))) {
    return false;
  }
  fonts_.Load(instance, dwrite_.get());
  CreateTextLook();
  return true;
}

void Painter::CreateTextLook() {
  // Without colour fringes to sharpen it, text needs more contrast than the Windows default.
  constexpr float kGamma = 1.8f;
  constexpr float kContrast = 1.0f;
  const auto factory = dwrite_.As<IDWriteFactory1>(__uuidof(IDWriteFactory1));
  if (factory) {
    factory->CreateCustomRenderingParams(kGamma, kContrast, kContrast, 0.0f,
                                         DWRITE_PIXEL_GEOMETRY_FLAT,
                                         DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, text_look_.Out());
  }
}

void Painter::CreateFormats(UINT dpi) {
  struct Style {
    float size;
    DWRITE_FONT_WEIGHT weight;
    bool icons;
  };
  static constexpr Style kStyle[kStyles] = {
      {14, DWRITE_FONT_WEIGHT_MEDIUM, false}, {10.5f, DWRITE_FONT_WEIGHT_BOLD, false},
      {13, DWRITE_FONT_WEIGHT_NORMAL, true},  {15, DWRITE_FONT_WEIGHT_MEDIUM, false},
      {16, DWRITE_FONT_WEIGHT_MEDIUM, false}, {12, DWRITE_FONT_WEIGHT_MEDIUM, false},
      {14, DWRITE_FONT_WEIGHT_BOLD, false},   {16, DWRITE_FONT_WEIGHT_NORMAL, true},
      {19, DWRITE_FONT_WEIGHT_BOLD, false},   {12, DWRITE_FONT_WEIGHT_NORMAL, true}};
  for (size_t i = 0; i < kStyles; ++i) {
    const Style& style = kStyle[i];
    float size = style.size * static_cast<float>(dpi) / 96.0f;
    // The lines of the icons only fall on whole pixels at even sizes.
    if (style.icons) size = 2 * std::round(size / 2);
    sizes_[i] = style.icons ? static_cast<int>(size) : 0;
    if (FAILED(dwrite_->CreateTextFormat(style.icons ? L"Segoe Fluent Icons" : fonts_.family(),
                                         style.icons ? nullptr : fonts_.collection(), style.weight,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                         L"", formats_[i].Out()))) {
      continue;
    }
    formats_[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    formats_[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    ComPtr<IDWriteInlineObject> ellipsis;
    const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(formats_[i].get(), ellipsis.Out()))) {
      formats_[i]->SetTrimming(&trimming, ellipsis.get());
    }
  }
  format_dpi_ = dpi;
}

bool Painter::Begin(HDC dc, const RECT& area, UINT dpi) {
  if (!d2d_) return false;
  if (!target_) {
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (FAILED(d2d_->CreateDCRenderTarget(&properties, target_.Out()))) return false;
  }
  if (format_dpi_ != dpi) CreateFormats(dpi);
  const RECT whole{0, 0, area.right - area.left, area.bottom - area.top};
  if (FAILED(target_->BindDC(dc, &whole))) return false;
  target_->BeginDraw();
  target_->SetTransform(
      D2D1::Matrix3x2F::Translation(static_cast<float>(-area.left), static_cast<float>(-area.top)));
  target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);  // ClearType needs opaque
  target_->SetTextRenderingParams(text_look_.get());
  return true;
}

void Painter::Release() {
  brush_.Reset();
  target_.Reset();
  shapes_.clear();
  d2d_.Reset();
}

void Painter::End() {
  if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
    brush_.Reset();
    target_.Reset();
  }
}

ID2D1SolidColorBrush* Painter::Brush(Color color) {
  if (brush_) {
    brush_->SetColor(ToColor(color));
  } else {
    target_->CreateSolidColorBrush(ToColor(color), brush_.Out());
  }
  return brush_.get();
}

void Painter::Clear(Color color) { target_->Clear(ToColor(color)); }

void Painter::PushClip(const RECT& rect) {
  target_->PushAxisAlignedClip(ToRect(rect), D2D1_ANTIALIAS_MODE_ALIASED);
}

void Painter::PopClip() { target_->PopAxisAlignedClip(); }

void Painter::PushScale(float x, float y, float scale) {
  D2D1_MATRIX_3X2_F now{};
  target_->GetTransform(&now);
  if (scaled_ < static_cast<int>(std::size(scales_))) scales_[scaled_] = now;
  ++scaled_;
  target_->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F(x, y)) *
                        *D2D1::Matrix3x2F::ReinterpretBaseType(&now));
}

void Painter::PopScale() {
  if (scaled_ == 0) return;
  --scaled_;
  if (scaled_ < static_cast<int>(std::size(scales_))) target_->SetTransform(scales_[scaled_]);
}

void Painter::Fill(const RECT& rect, Color color) {
  if (ID2D1SolidColorBrush* brush = Brush(color)) target_->FillRectangle(ToRect(rect), brush);
}

void Painter::FillRound(const RECT& rect, float radius, Color color) {
  if (ID2D1SolidColorBrush* brush = Brush(color)) {
    target_->FillRoundedRectangle(D2D1::RoundedRect(ToRect(rect), radius, radius), brush);
  }
}

void Painter::StrokeRound(const RECT& rect, float radius, Color color, float line) {
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!brush) return;
  // Inside the rectangle.
  const float half = line / 2;
  D2D1_RECT_F r = ToRect(rect);
  r.left += half, r.top += half, r.right -= half, r.bottom -= half;
  target_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius - half, radius - half), brush, line);
}
float TextLine::XOf(UINT32 index) const {
  float x = 0;
  float y = 0;
  DWRITE_HIT_TEST_METRICS metrics{};
  layout->HitTestTextPosition(index, FALSE, &x, &y, &metrics);
  return x;
}

UINT32 TextLine::IndexAt(float x) const {
  BOOL trailing = FALSE;
  BOOL inside = FALSE;
  DWRITE_HIT_TEST_METRICS metrics{};
  layout->HitTestPoint(x, height / 2, &trailing, &inside, &metrics);
  return metrics.textPosition + (trailing ? metrics.length : 0);
}

TextLine Painter::Line(std::wstring_view text, TextStyle style, UINT dpi) {
  constexpr float kUnlimited = 1e6f;
  if (format_dpi_ != dpi) CreateFormats(dpi);
  TextLine line;
  IDWriteTextFormat* format = formats_[static_cast<size_t>(style)].get();
  if (!format || FAILED(dwrite_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                                  format, kUnlimited, 0, line.layout.Out()))) {
    return line;
  }
  // The format is shared with centred and trimmed text.
  const DWRITE_TRIMMING whole{DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0};
  line.layout->SetTrimming(&whole, nullptr);
  line.layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
  line.layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
  DWRITE_TEXT_METRICS metrics{};
  line.layout->GetMetrics(&metrics);
  line.width = metrics.widthIncludingTrailingWhitespace;
  line.height = metrics.height;
  return line;
}

TextLine Painter::Block(std::wstring_view text, TextStyle style, UINT dpi, float width) {
  TextLine block = Line(text, style, dpi);
  if (!block.layout) return block;
  block.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
  block.layout->SetMaxWidth(width);
  DWRITE_TEXT_METRICS metrics{};
  block.layout->GetMetrics(&metrics);
  block.width = metrics.width;
  block.height = metrics.height;
  return block;
}

void Painter::DrawLine(const TextLine& line, float x, float middle, Color color) {
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!line.layout || !brush) return;
  target_->DrawTextLayout(D2D1::Point2F(x, middle - line.height / 2), line.layout.get(), brush,
                          D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void Painter::FillRoundF(float left, float top, float right, float bottom, float radius,
                         Color color) {
  if (ID2D1SolidColorBrush* brush = Brush(color)) {
    target_->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), radius, radius), brush);
  }
}

void Painter::Ring(float x, float y, float radius, float line, float turn, Color color) {
  constexpr float kSweep = 4.9f;  // radians
  ComPtr<ID2D1PathGeometry> path;
  ComPtr<ID2D1GeometrySink> sink;
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!brush || FAILED(d2d_->CreatePathGeometry(path.Out())) || FAILED(path->Open(sink.Out()))) {
    return;
  }
  const auto at = [&](float angle) {
    return D2D1::Point2F(x + radius * std::cos(angle), y + radius * std::sin(angle));
  };
  sink->BeginFigure(at(turn), D2D1_FIGURE_BEGIN_HOLLOW);
  sink->AddArc(D2D1::ArcSegment(at(turn + kSweep), D2D1::SizeF(radius, radius), 0,
                                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
  sink->EndFigure(D2D1_FIGURE_END_OPEN);
  if (SUCCEEDED(sink->Close())) target_->DrawGeometry(path.get(), brush, line);
}

void Painter::Image(const uint32_t* pixels, int size, const RECT& rect, float opacity) {
  const auto side = static_cast<UINT32>(size);
  ComPtr<ID2D1Bitmap> bitmap;
  const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
  if (SUCCEEDED(target_->CreateBitmap(D2D1::SizeU(side, side), pixels, side * 4, &properties,
                                      bitmap.Out()))) {
    target_->DrawBitmap(bitmap.get(), ToRect(rect), opacity);
  }
}

ID2D1PathGeometry* Painter::Shape(wchar_t glyph) {
  const auto [it, fresh] = shapes_.try_emplace(glyph);
  if (!fresh) return it->second.get();
  const char* path = IconPath(glyph);
  ComPtr<ID2D1PathGeometry> shape;
  ComPtr<ID2D1GeometrySink> sink;
  if (!path || FAILED(d2d_->CreatePathGeometry(shape.Out())) || FAILED(shape->Open(sink.Out()))) {
    return nullptr;
  }
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);
  const bool read = ReadPath(path, sink.get());
  if (FAILED(sink->Close()) || !read) return nullptr;
  it->second = std::move(shape);
  return it->second.get();
}

// An icon of one glyph, as a shape where there is one. The box of the path has a margin of a
// twelfth on each side: the shape grows by as much, to stand as large as the glyph of the font.
bool Painter::DrawShape(std::wstring_view text, const RECT& place, Color color) {
  if (text.size() != 1) return false;
  ID2D1PathGeometry* shape = Shape(text[0]);
  ID2D1SolidColorBrush* brush = shape ? Brush(color) : nullptr;
  if (!brush) return false;
  constexpr float kBox = 960;
  constexpr float kGrow = 1.25f;
  const float size = static_cast<float>(place.right - place.left) * kGrow;
  const float x = static_cast<float>(place.left + place.right) / 2 - size / 2;
  const float y = static_cast<float>(place.top + place.bottom) / 2 + size / 2;
  D2D1_MATRIX_3X2_F now{};
  target_->GetTransform(&now);
  target_->SetTransform(D2D1::Matrix3x2F::Scale(size / kBox, size / kBox) *
                        D2D1::Matrix3x2F::Translation(x, y) *
                        *D2D1::Matrix3x2F::ReinterpretBaseType(&now));
  target_->FillGeometry(shape, brush);
  target_->SetTransform(now);
  return true;
}

void Painter::Text(std::wstring_view text, const RECT& rect, TextStyle style, Color color,
                   TextAlign align) {
  IDWriteTextFormat* format = formats_[static_cast<size_t>(style)].get();
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!format || !brush) return;
  format->SetTextAlignment(align == TextAlign::kCenter ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                       : DWRITE_TEXT_ALIGNMENT_LEADING);
  RECT place = rect;
  const int size = sizes_[static_cast<size_t>(style)];
  if (size > 0 && align == TextAlign::kCenter) {
    place.left += (rect.right - rect.left - size) / 2;
    place.top += (rect.bottom - rect.top - size) / 2;
    place.right = place.left + size;
    place.bottom = place.top + size;
    if (DrawShape(text, place, color)) return;
  } else if (size > 0) {
    const LONG top = (rect.top + rect.bottom - size) / 2;
    if (DrawShape(text, {rect.left, top, rect.left + size, top + size}, color)) return;
  }
  target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format, ToRect(place), brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

}  // namespace sill
