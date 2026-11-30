// Blocking download, for worker threads only.
#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace sill {

// Follows redirects. Only https, or plain http to this PC. Empty unless the answer is a complete
// 200 of at most `max_bytes`.
std::optional<std::string> Download(const std::wstring& url, size_t max_bytes);

}  // namespace sill
