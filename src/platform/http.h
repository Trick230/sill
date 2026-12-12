// Blocking download, for worker threads only.
#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace sill {

// Follows redirects. Only https, or plain http to this PC. Empty unless the answer is a complete
// 200 of at most `max_bytes`.
// Linux (libcurl, loaded at run time; none found: empty): redirects may only go to https, so a
// redirect from http://localhost to plain http is refused. A body with neither Content-Length nor
// chunking ends when the connection does, so a cut there may go unseen.
std::optional<std::string> Download(const std::wstring& url, size_t max_bytes);

}  // namespace sill
