#include "core/free_path.h"

namespace sill {

std::wstring FreePath(const std::wstring& path,
                      const std::function<bool(const std::wstring&)>& taken) {
  if (!taken(path)) return path;
  const size_t slash = path.find_last_of(L"\\/");
  size_t dot = path.find_last_of(L'.');
  if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) dot = path.size();
  for (int i = 2; i < 1'000; ++i) {
    std::wstring other = path.substr(0, dot) + L" (" + std::to_wstring(i) + L")" + path.substr(dot);
    if (!taken(other)) return other;
  }
  return path;
}

}  // namespace sill
