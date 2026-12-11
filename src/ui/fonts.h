// The interface font, embedded in the executable. Nothing is installed.
#pragma once

#include <windows.h>

#include <dwrite_3.h>

#include "platform/com_ptr.h"

namespace sill {

inline constexpr wchar_t kFontFamily[] = L"Nunito";
inline constexpr wchar_t kFallbackFamily[] = L"Segoe UI Variable Text";

// The same one for the controls of Windows.
const wchar_t* GdiFontFamily(HINSTANCE instance);

class Fonts {
 public:
  Fonts() = default;
  ~Fonts();
  Fonts(const Fonts&) = delete;
  Fonts& operator=(const Fonts&) = delete;

  // When it fails, family() is the Windows font.
  void Load(HINSTANCE instance, IDWriteFactory5* factory);

  const wchar_t* family() const { return collection_ ? kFontFamily : kFallbackFamily; }
  IDWriteFontCollection* collection() const { return collection_.get(); }

 private:
  ComPtr<IDWriteFactory5> factory_;
  ComPtr<IDWriteInMemoryFontFileLoader> loader_;
  ComPtr<IDWriteFontCollection1> collection_;
};

}  // namespace sill
