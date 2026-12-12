#include "core/path.h"
#include "core/utf.h"
#include "core/zip_reader.h"
#include "platform/file.h"

namespace sill {

bool Unzip(std::string_view zip, const std::wstring& folder) {
  return ReadZipEach(zip, [&folder](std::string_view name, std::string_view data) {
    // The names were made safe by the reader: relative, no "..", nothing the systems treat apart.
    std::wstring parent = folder;
    while (true) {
      const size_t slash = name.find('/');
      if (slash == std::string_view::npos) break;
      parent = JoinPath(parent, FromUtf8(name.substr(0, slash)));
      name.remove_prefix(slash + 1);
    }
    // Makes the ancestors too, on both systems.
    if (parent != folder && !EnsureDirectory(parent)) return false;
    return WriteNewFile(JoinPath(parent, FromUtf8(name)), data);
  });
}

}  // namespace sill
