#include "ui/icon_cache.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/url_input.h"
#include "platform/file.h"

namespace sill {
namespace {

constexpr size_t kMaxBytes = 256 << 10;
constexpr size_t kMaxImages = 96;  // more than any window shows at once
constexpr uint64_t kDayMs = 24ull * 60 * 60 * 1000;
constexpr uint64_t kRefreshMs = 30 * kDayMs;
constexpr uint64_t kRemoveMs = 60 * kDayMs;

uint64_t HashHost(const std::wstring& host) {
  uint64_t hash = 14695981039346656037ull;  // FNV-1a
  for (const wchar_t c : host) {
    hash ^= static_cast<uint64_t>(c);
    hash *= 1099511628211ull;
  }
  return hash;
}

}  // namespace

std::wstring IconCache::PathFor(const std::wstring& host) const {
  return dir_ + L"\\" + std::to_wstring(HashHost(host)) + L".png";
}

void IconCache::Put(std::wstring_view url, const std::string& png) {
  if (png.empty() || png.size() > kMaxBytes || !IsWebUrl(url)) return;
  const std::wstring host = DisplayHost(url);
  const std::wstring path = PathFor(host);
  const auto age = FileAgeMs(path);
  if (age && *age < kRefreshMs && ReadWholeFile(path) == png) return;
  if (!cleaned_) {
    cleaned_ = true;
    EnsureDirectory(dir_);
    RemoveOldFiles();
  }
  WriteCacheFile(path, png);
  images_.erase(host);
}

const IconImage* IconCache::Get(std::wstring_view url, int size) {
  if (size != size_ || images_.size() > kMaxImages) images_.clear();
  size_ = size;
  if (!IsWebUrl(url)) return nullptr;
  std::wstring host = DisplayHost(url);
  auto it = images_.find(host);
  if (it == images_.end()) {
    const auto png = ReadWholeFile(PathFor(host));
    it = images_.emplace(std::move(host), png ? Decode(*png, size) : IconImage{}).first;
  }
  return it->second.pixels.empty() ? nullptr : &it->second;
}

const IconImage& IconCache::Tile(COLORREF color, int size) {
  IconImage& tile = tiles_[color];
  if (tile.size == size) return tile;
  tile.size = size;
  tile.pixels.assign(static_cast<size_t>(size) * static_cast<size_t>(size), 0);
  const float half = static_cast<float>(size) / 2;
  const float radius = half / 2;
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      // Distance from the pixel to the edge; the last pixel fades.
      const float dx =
          std::max(std::abs(static_cast<float>(x) + 0.5f - half) - (half - radius), 0.f);
      const float dy =
          std::max(std::abs(static_cast<float>(y) + 0.5f - half) - (half - radius), 0.f);
      const float inside = std::clamp(radius + 0.5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
      const auto alpha = static_cast<uint32_t>(inside * 255 + 0.5f);
      const auto channel = [alpha](uint32_t value) { return value * alpha / 255; };
      tile.pixels[static_cast<size_t>(y * size + x)] =
          (alpha << 24) | (channel(GetRValue(color)) << 16) | (channel(GetGValue(color)) << 8) |
          channel(GetBValue(color));
    }
  }
  return tile;
}

IconImage IconCache::Decode(const std::string& png, int size) {
  if (png.empty() || png.size() > kMaxBytes) return {};
  if (!factory_ && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                           __uuidof(IWICImagingFactory),
                                           reinterpret_cast<void**>(factory_.Out())))) {
    return {};
  }
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICBitmapScaler> scaler;
  ComPtr<IWICFormatConverter> converter;
  UINT width = 0;
  UINT height = 0;
  auto* bytes = reinterpret_cast<BYTE*>(const_cast<char*>(png.data()));  // only read
  if (FAILED(factory_->CreateStream(stream.Out())) ||
      FAILED(stream->InitializeFromMemory(bytes, static_cast<DWORD>(png.size()))) ||
      FAILED(factory_->CreateDecoderFromStream(stream.get(), nullptr,
                                               WICDecodeMetadataCacheOnDemand, decoder.Out())) ||
      FAILED(decoder->GetFrame(0, frame.Out())) || FAILED(frame->GetSize(&width, &height))) {
    return {};
  }
  // One that is only a little too small would be blurred: it stands as it is, in the middle.
  const bool close =
      width == height && static_cast<int>(width) < size && static_cast<int>(width) * 5 >= size * 4;
  const auto side = close ? width : static_cast<UINT>(size);
  if (FAILED(factory_->CreateBitmapScaler(scaler.Out())) ||
      FAILED(scaler->Initialize(frame.get(), side, side, WICBitmapInterpolationModeFant)) ||
      FAILED(factory_->CreateFormatConverter(converter.Out())) ||
      FAILED(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppPBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom))) {
    return {};
  }
  IconImage image;
  image.size = size;
  image.pixels.resize(static_cast<size_t>(size) * static_cast<size_t>(size));
  const UINT stride = static_cast<UINT>(size) * 4;
  const UINT before = (static_cast<UINT>(size) - side) / 2;  // at the left and above
  const size_t first = static_cast<size_t>(before) * static_cast<size_t>(size) + before;
  if (FAILED(converter->CopyPixels(
          nullptr, stride, static_cast<UINT>((image.pixels.size() - first) * sizeof(uint32_t)),
          reinterpret_cast<BYTE*>(image.pixels.data() + first)))) {
    return {};
  }
  return image;
}

void IconCache::RemoveOldFiles() const {
  WIN32_FIND_DATAW found;
  const HANDLE search = FindFirstFileW((dir_ + L"\\*.png").c_str(), &found);
  if (search == INVALID_HANDLE_VALUE) return;
  do {
    const std::wstring path = dir_ + L"\\" + found.cFileName;
    const auto age = FileAgeMs(path);
    if (age && *age > kRemoveMs) DeleteFileW(path.c_str());
  } while (FindNextFileW(search, &found));
  FindClose(search);
}

}  // namespace sill
