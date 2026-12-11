// Antialiased drawing on the CPU. No GPU device is created for the window: a D3D device costs far
// more memory than this interface needs.
#pragma once

#include <windows.h>

#include <d2d1.h>
#include <dwrite_3.h>

#include <cstdint>
#include <map>
#include <string_view>

#include "platform/com_ptr.h"
#include "ui/fonts.h"
#include "ui/theme.h"

namespace sill {

enum class TextStyle {
  kBody,
  kTile,
  kIcon,
  kMessage,
  kField,
  kSmall,
  kStrong,
  kGlyph,
  kTitle,
  kSmallIcon
};
enum class TextAlign { kLeft, kCenter };

// One line of text whose letters have a known place.
struct TextLine {
  ComPtr<IDWriteTextLayout> layout;
  float width = 0;
  float height = 0;

  float XOf(UINT32 index) const;
  UINT32 IndexAt(float x) const;
};

class Painter {
 public:
  bool Create(HINSTANCE instance);

  // Draws into `dc`, which holds the `area` of the window from its corner. Coordinates are physical
  // pixels of the window.
  bool Begin(HDC dc, const RECT& area, UINT dpi);
  void End();
  void Release();  // what it draws with; nothing is drawn any more

  void Clear(Color color);  // replaces what is there, transparency included
  void PushClip(const RECT& rect);
  void PopClip();
  // What is drawn until PopScale grows or shrinks about a point.
  void PushScale(float x, float y, float scale);
  void PopScale();
  void Fill(const RECT& rect, Color color);
  void FillRound(const RECT& rect, float radius, Color color);
  void StrokeRound(const RECT& rect, float radius, Color color, float line = 1.0f);
  void FillRoundF(float left, float top, float right, float bottom, float radius, Color color);
  // Can be asked for at any time. `middle` is the height of its centre.
  TextLine Line(std::wstring_view text, TextStyle style,
                UINT dpi);  // Over as many lines as it needs. DrawLine draws it too.
  TextLine Block(std::wstring_view text, TextStyle style, UINT dpi, float width);
  void DrawLine(const TextLine& line, float x, float middle, Color color);
  // Three quarters of a circle, as a sign that something is under way.
  void Ring(float x, float y, float radius, float line, float turn, Color color);
  // Premultiplied BGRA, `size` pixels wide and high.
  void Image(const uint32_t* pixels, int size, const RECT& rect, float opacity = 1.0f);
  void Text(std::wstring_view text, const RECT& rect, TextStyle style, Color color,
            TextAlign align);

 private:
  static constexpr size_t kStyles = 10;

  void CreateTextLook();
  void CreateFormats(UINT dpi);
  ID2D1SolidColorBrush* Brush(Color color);
  ID2D1PathGeometry* Shape(wchar_t glyph);  // of an icon drawn as a shape; made once
  bool DrawShape(std::wstring_view text, const RECT& place, Color color);

  ComPtr<ID2D1Factory> d2d_;
  ComPtr<IDWriteFactory5> dwrite_;
  ComPtr<IDWriteRenderingParams1> text_look_;
  Fonts fonts_;
  ComPtr<ID2D1DCRenderTarget> target_;
  ComPtr<ID2D1SolidColorBrush> brush_;
  ComPtr<IDWriteTextFormat> formats_[kStyles];
  int sizes_[kStyles]{};                                 // of the icons, in pixels
  std::map<wchar_t, ComPtr<ID2D1PathGeometry>> shapes_;  // empty for a path that could not be read
  D2D1_MATRIX_3X2_F scales_[4]{};
  int scaled_ = 0;
  UINT format_dpi_ = 0;
};

}  // namespace sill
