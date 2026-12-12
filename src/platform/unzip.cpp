#include "core/path.h"
#include "core/utf.h"
#include "core/zip_reader.h"
#include "platform/file.h"

namespace sill {

bool Unzip(std::string_view zip, const std::wstring& folder) {
  return ReadZipEach(zip, [&folder](std::string_view name, std::string_view data) {
    // The names were made safe by the reader: relative, no "..", nothing the systems treat apart.
    std::wstring path = folder;
    while (true) {
      const size_t slash = name.find('/');
      const bool last = slash == std::string_view::npos;
      path = JoinPath(path, FromUtf8(name.substr(0, slash)));
      if (last) return WriteNewFile(path, data);
      if (!EnsureDirectory(path)) return false;
      name.remove_prefix(slash + 1);
    }
  });
}

}  // namespace sill
