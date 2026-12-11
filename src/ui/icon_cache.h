// Site icons, one per host, kept on disk so restored tabs show theirs without loading a page.
#pragma once

#include <windows.h>

#include <wincodec.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "platform/com_ptr.h"

namespace sill {

struct IconImage {
  int size = 0;
  std::vector<uint32_t> pixels;  // premultiplied BGRA, size * size
};

class IconCache {
 public:
  explicit IconCache(std::wstring dir) : dir_(std::move(dir)) {}
  IconCache(const IconCache&) = delete;
  IconCache& operator=(const IconCache&) = delete;

  void Put(std::wstring_view url, const std::string& png);

  void Clear() {
    images_.clear();
    tiles_.clear();
  }

  // Null when the site has no known icon. Valid until the next call.
  const IconImage* Get(std::wstring_view url, int size);

  // Rounded square. Drawn once here because Direct2D keeps far more memory for many rounded shapes.
  const IconImage& Tile(COLORREF color, int size);

 private:
  std::wstring PathFor(const std::wstring& host) const;
  IconImage Decode(const std::string& png, int size);
  void RemoveOldFiles() const;

  std::wstring dir_;
  std::map<std::wstring, IconImage> images_;  // an empty image means there is none
  std::map<COLORREF, IconImage> tiles_;
  int size_ = 0;
  bool cleaned_ = false;
  ComPtr<IWICImagingFactory> factory_;
};

}  // namespace sill
