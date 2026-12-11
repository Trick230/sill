// Placeholder until the Linux implementation: fails closed.
#include "platform/crypto.h"

namespace sill {

std::string Sha256(std::string_view) { return {}; }

bool IsSigned(std::string_view, std::string_view, std::string_view, std::string_view) {
  return false;
}

std::string RandomBytes(size_t) { return {}; }

std::optional<std::string> Protect(std::string_view) { return std::nullopt; }
std::optional<std::string> Unprotect(std::string_view) { return std::nullopt; }

}  // namespace sill
