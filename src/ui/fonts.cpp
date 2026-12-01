#include "ui/fonts.h"

namespace sill {
namespace {

constexpr int kFontResource = 1;  // resources/sill.rc

}  // namespace

const wchar_t* GdiFontFamily(HINSTANCE instance) {
  static const bool loaded = [instance] {
    const HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(kFontResource), RT_RCDATA);
    const HGLOBAL handle = resource ? LoadResource(instance, resource) : nullptr;
    void* data = handle ? LockResource(handle) : nullptr;
    DWORD fonts = 0;
    return data && AddFontMemResourceEx(data, SizeofResource(instance, resource), nullptr, &fonts);
  }();
  return loaded ? kFontFamily : kFallbackFamily;
}

Fonts::~Fonts() {
  collection_.Reset();
  if (loader_) factory_->UnregisterFontFileLoader(loader_.get());
}

void Fonts::Load(HINSTANCE instance, IDWriteFactory5* factory) {
  const HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(kFontResource), RT_RCDATA);
  const HGLOBAL handle = resource ? LoadResource(instance, resource) : nullptr;
  void* data = handle ? LockResource(handle) : nullptr;
  const DWORD size = resource ? SizeofResource(instance, resource) : 0;
  if (!data || size == 0) return;

  factory_ = ComPtr<IDWriteFactory5>::Share(factory);
  ComPtr<IDWriteFontFile> file;
  ComPtr<IDWriteFontSetBuilder1> builder;
  ComPtr<IDWriteFontSet> set;
  if (!factory || FAILED(factory->CreateInMemoryFontFileLoader(loader_.Out())) ||
      FAILED(factory->RegisterFontFileLoader(loader_.get()))) {
    loader_.Reset();
    return;
  }
  // The resource stays mapped for the life of the process, so the font is not copied.
  if (FAILED(loader_->CreateInMemoryFontFileReference(factory, data, size, loader_.get(),
                                                      file.Out())) ||
      FAILED(factory->CreateFontSetBuilder(builder.Out())) ||
      FAILED(builder->AddFontFile(file.get())) || FAILED(builder->CreateFontSet(set.Out()))) {
    return;
  }
  factory->CreateFontCollectionFromFontSet(set.get(), collection_.Out());
}

}  // namespace sill
