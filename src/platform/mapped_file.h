// A file seen as memory. Windows reads only the parts that are used.
#pragma once

#include <string>
#include <string_view>

#include "platform/handle.h"

namespace sill {

class MappedFile {
 public:
  // Empty when the file is missing or has no content.
  explicit MappedFile(const std::wstring& path) {
    // Shared for deletion too, so that a newer version can take its place meanwhile.
    const UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ,
                                        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_RANDOM_ACCESS, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0) return;
    const UniqueHandle mapping(
        CreateFileMappingW(file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
    if (!mapping) return;
    data_ = static_cast<const char*>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, 0));
    if (data_) size_ = static_cast<size_t>(size.QuadPart);
  }
  MappedFile(const MappedFile&) = delete;
  MappedFile& operator=(const MappedFile&) = delete;
  ~MappedFile() {
    if (data_) UnmapViewOfFile(data_);
  }

  std::string_view view() const { return {data_, size_}; }

 private:
  const char* data_ = nullptr;
  size_t size_ = 0;
};

}  // namespace sill
