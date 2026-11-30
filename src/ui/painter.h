// Antialiased drawing on the CPU. No GPU device is created for the window: a D3D device costs far
// more memory than this interface needs.
#pragma once

#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>

#include <cstdint>
#include <string_view>

#include "engine/com.h"

namespace sill {

enum class TextStyle { kBody, kTile, kIcon, kMessage };
enum class TextAlign { kLeft, kCenter };

class Painter {
 public:
  bool Create();

  // Draws into `dc`, whose `rect` becomes the drawing area. Coordinates are physical pixels.
  bool Begin(HDC dc, const RECT& rect, UINT dpi);
  void End();

  void Fill(const RECT& rect, COLORREF color);
  void FillRound(const RECT& rect, float radius, COLORREF color);
  void StrokeRound(const RECT& rect, float radius, COLORREF color);
  // Premultiplied BGRA, `size` pixels wide and high.
  void Image(const uint32_t* pixels, int size, const RECT& rect);
  void Text(std::wstring_view text, const RECT& rect, TextStyle style, COLORREF color,
            TextAlign align);

 private:
  static constexpr size_t kStyles = 4;

  void CreateFormats(UINT dpi);
  ID2D1SolidColorBrush* Brush(COLORREF color);

  ComPtr<ID2D1Factory> d2d_;
  ComPtr<IDWriteFactory> dwrite_;
  ComPtr<ID2D1DCRenderTarget> target_;
  ComPtr<ID2D1SolidColorBrush> brush_;
  ComPtr<IDWriteTextFormat> formats_[kStyles];
  UINT format_dpi_ = 0;
};

}  // namespace sill
