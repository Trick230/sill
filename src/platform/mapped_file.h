// A file seen as memory. Only the parts that are used are read.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace sill {

class MappedFile {
 public:
  // Empty when the file is missing or has no content.
  explicit MappedFile(const std::wstring& path);
  MappedFile(const MappedFile&) = delete;
  MappedFile& operator=(const MappedFile&) = delete;
  ~MappedFile();

  std::string_view view() const { return {data_, size_}; }

 private:
  const char* data_ = nullptr;
  size_t size_ = 0;
};

}  // namespace sill
