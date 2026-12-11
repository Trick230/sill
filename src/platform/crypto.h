// Hashes, signatures and protected data.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace sill {

std::string Sha256(std::string_view data);  // 32 bytes, or empty

// Whether the key, as X.509 writes it, signed the first and then the second.
bool IsSigned(std::string_view key, std::string_view signature, std::string_view first,
              std::string_view second);

std::string RandomBytes(size_t count);

// So that only this user can read it: DPAPI on Windows, a key in the Secret Service on Linux
// (without one nothing is protected).
std::optional<std::string> Protect(std::string_view data);
std::optional<std::string> Unprotect(std::string_view data);

}  // namespace sill
