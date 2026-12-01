#include "ui/wallpaper.h"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sill {
namespace {

// So small that enlarging it is most of the blur, and it costs 36 KB.
constexpr int kSide = 96;
constexpr int kBlur = 3;    // pixels of the small one at each side
constexpr int kPasses = 3;  // which make it round

std::wstring DesktopPath() {
  wchar_t path[MAX_PATH]{};
  SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0);
  return path;
}

// The mean of the pixels around each one, along the lines.
void BlurLines(const std::vector<uint32_t>& from, std::vector<uint32_t>& to) {
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      uint32_t sums[3]{};
      for (int i = -kBlur; i <= kBlur; ++i) {
        const uint32_t pixel =
            from[static_cast<size_t>(y * kSide + std::clamp(x + i, 0, kSide - 1))];
        for (int c = 0; c < 3; ++c) sums[c] += (pixel >> (8 * c)) & 0xFF;
      }
      constexpr uint32_t kCount = 2 * kBlur + 1;
      // Turned, so that twice does both ways.
      to[static_cast<size_t>(x * kSide + y)] =
          0xFF000000u | (sums[2] / kCount) << 16 | (sums[1] / kCount) << 8 | sums[0] / kCount;
    }
  }
}

}  // namespace

void Wallpaper::Clear() {
  pixels_ = {};
  loaded_ = false;
}

void Wallpaper::Load() {
  std::wstring path = DesktopPath();
  WIN32_FILE_ATTRIBUTE_DATA file{};
  GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &file);
  if (loaded_ && path == path_ && CompareFileTime(&file.ftLastWriteTime, &written_) == 0) return;
  path_ = std::move(path);
  written_ = file.ftLastWriteTime;
  loaded_ = path_.empty();
  pixels_ = {};
  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICBitmapScaler> scaler;
  ComPtr<IWICFormatConverter> converter;
  UINT width = 0;
  UINT height = 0;
  if (path_.empty() ||
      FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              __uuidof(IWICImagingFactory),
                              reinterpret_cast<void**>(factory.Out()))) ||
      FAILED(factory->CreateDecoderFromFilename(path_.c_str(), nullptr, GENERIC_READ,
                                                WICDecodeMetadataCacheOnDemand, decoder.Out())) ||
      FAILED(decoder->GetFrame(0, frame.Out())) || FAILED(frame->GetSize(&width, &height)) ||
      width == 0 || height == 0 || FAILED(factory->CreateBitmapScaler(scaler.Out())) ||
      FAILED(scaler->Initialize(frame.get(), kSide, kSide, WICBitmapInterpolationModeFant)) ||
      FAILED(factory->CreateFormatConverter(converter.Out())) ||
      FAILED(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom))) {
    return;
  }
  std::vector<uint32_t> pixels(kSide * kSide);
  if (FAILED(converter->CopyPixels(nullptr, kSide * 4, kSide * kSide * 4,
                                   reinterpret_cast<BYTE*>(pixels.data())))) {
    return;
  }
  std::vector<uint32_t> turned(pixels.size());
  for (int i = 0; i < kPasses; ++i) {
    BlurLines(pixels, turned);
    BlurLines(turned, pixels);
  }
  shape_ = static_cast<float>(width) / static_cast<float>(height);
  pixels_ = std::move(pixels);
  loaded_ = true;
}

void Wallpaper::Paint(Painter& painter, HWND hwnd) const {
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
  RECT place = monitor.rcMonitor;
  MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&place), 2);
  if (pixels_.empty()) {
    painter.Fill(place, Color(GetSysColor(COLOR_DESKTOP)));
    return;
  }
  // It fills the screen, and what does not fit goes over two of the edges.
  const auto wide = static_cast<float>(place.right - place.left);
  const auto high = static_cast<float>(place.bottom - place.top);
  const int more_wide = static_cast<int>(std::lround(std::max(0.0f, high * shape_ - wide) / 2));
  const int more_high = static_cast<int>(std::lround(std::max(0.0f, wide / shape_ - high) / 2));
  InflateRect(&place, more_wide, more_high);
  painter.Image(pixels_.data(), kSide, place);
}

}  // namespace sill
