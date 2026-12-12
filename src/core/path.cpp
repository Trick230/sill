#include "core/path.h"

namespace sill {

std::wstring JoinPath(std::wstring_view folder, std::wstring_view name) {
  if (folder.empty()) return std::wstring(name);
  std::wstring out(folder);
  if (out.back() != kPathSeparator) out += kPathSeparator;
  out += name;
  return out;
}

}  // namespace sill
