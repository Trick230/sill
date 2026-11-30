// A bitmap with transparency to draw on before it is copied to a window.
#pragma once

#include <windows.h>

namespace sill {

class BackBuffer {
 public:
  BackBuffer(HDC target, int width, int height)
      : target_(target), width_(width), height_(height), dc_(CreateCompatibleDC(target)) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    bitmap_ = CreateDIBSection(target, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap_) old_ = SelectObject(dc_, bitmap_);
  }
  BackBuffer(const BackBuffer&) = delete;
  BackBuffer& operator=(const BackBuffer&) = delete;
  ~BackBuffer() {
    if (bitmap_) {
      SelectObject(dc_, old_);
      DeleteObject(bitmap_);
    }
    DeleteDC(dc_);
  }

  HDC dc() const { return dc_; }
  explicit operator bool() const { return bitmap_ != nullptr; }

  // Copies the pixels with their transparency.
  void Present() const { BitBlt(target_, 0, 0, width_, height_, dc_, 0, 0, SRCCOPY); }

 private:
  HDC target_;
  int width_;
  int height_;
  HDC dc_;
  HBITMAP bitmap_ = nullptr;
  HGDIOBJ old_ = nullptr;
};

}  // namespace sill