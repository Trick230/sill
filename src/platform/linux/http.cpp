// Placeholder until the Linux implementation: fails closed.
#include "platform/http.h"

namespace sill {

std::optional<std::string> Download(const std::wstring&, size_t) { return std::nullopt; }

}  // namespace sill
