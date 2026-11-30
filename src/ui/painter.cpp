#include "ui/painter.h"

namespace sill {
namespace {

D2D1_RECT_F ToRect(const RECT& r) {
  return D2D1::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                     static_cast<float>(r.right), static_cast<float>(r.bottom));
}

D2D1_COLOR_F ToColor(COLORREF c) {
  return D2D1::ColorF(static_cast<float>(GetRValue(c)) / 255.0f,
                      static_cast<float>(GetGValue(c)) / 255.0f,
                      static_cast<float>(GetBValue(c)) / 255.0f);
}

}  // namespace

bool Painter::Create() {
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                               reinterpret_cast<void**>(d2d_.Out())))) {
    return false;
  }
  return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(dwrite_.Out())));
}

void Painter::CreateFormats(UINT dpi) {
  struct Style {
    const wchar_t* family;
    float size;
  };
  static constexpr Style kStyle[kStyles] = {{L"Segoe UI Variable Text", 13},
                                            {L"Segoe UI Variable Text", 10},
                                            {L"Segoe Fluent Icons", 10},
                                            {L"Segoe UI Variable Text", 15}};
  for (size_t i = 0; i < kStyles; ++i) {
    const float size = kStyle[i].size * static_cast<float>(dpi) / 96.0f;
    if (FAILED(dwrite_->CreateTextFormat(kStyle[i].family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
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

bool Painter::Begin(HDC dc, const RECT& rect, UINT dpi) {
  if (!target_) {
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
    if (FAILED(d2d_->CreateDCRenderTarget(&properties, target_.Out()))) return false;
  }
  if (format_dpi_ != dpi) CreateFormats(dpi);
  if (FAILED(target_->BindDC(dc, &rect))) return false;
  target_->BeginDraw();
  return true;
}

void Painter::End() {
  if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
    brush_.Reset();
    target_.Reset();
  }
}

ID2D1SolidColorBrush* Painter::Brush(COLORREF color) {
  if (brush_) {
    brush_->SetColor(ToColor(color));
  } else {
    target_->CreateSolidColorBrush(ToColor(color), brush_.Out());
  }
  return brush_.get();
}

void Painter::Fill(const RECT& rect, COLORREF color) {
  if (ID2D1SolidColorBrush* brush = Brush(color)) target_->FillRectangle(ToRect(rect), brush);
}

void Painter::FillRound(const RECT& rect, float radius, COLORREF color) {
  if (ID2D1SolidColorBrush* brush = Brush(color)) {
    target_->FillRoundedRectangle(D2D1::RoundedRect(ToRect(rect), radius, radius), brush);
  }
}

void Painter::StrokeRound(const RECT& rect, float radius, COLORREF color) {
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!brush) return;
  D2D1_RECT_F r = ToRect(rect);
  r.left += 0.5f, r.top += 0.5f, r.right -= 0.5f, r.bottom -= 0.5f;
  target_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush, 1.0f);
}

void Painter::Image(const uint32_t* pixels, int size, const RECT& rect) {
  const auto side = static_cast<UINT32>(size);
  ComPtr<ID2D1Bitmap> bitmap;
  const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
  if (SUCCEEDED(target_->CreateBitmap(D2D1::SizeU(side, side), pixels, side * 4, &properties,
                                      bitmap.Out()))) {
    target_->DrawBitmap(bitmap.get(), ToRect(rect));
  }
}

void Painter::Text(std::wstring_view text, const RECT& rect, TextStyle style, COLORREF color,
                   TextAlign align) {
  IDWriteTextFormat* format = formats_[static_cast<size_t>(style)].get();
  ID2D1SolidColorBrush* brush = Brush(color);
  if (!format || !brush) return;
  format->SetTextAlignment(align == TextAlign::kCenter ? DWRITE_TEXT_ALIGNMENT_CENTER
                                                       : DWRITE_TEXT_ALIGNMENT_LEADING);
  target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format, ToRect(rect), brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
}

}  // namespace sill
