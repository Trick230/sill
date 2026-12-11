// Linux-only hook that lets tests run Protect and Unprotect without a keyring.
#pragma once

#include <string>

namespace sill::crypto_seam {

// When set, gives the 32-byte data key, or an empty string for none; the Secret Service is not
// used. Null in production.
extern std::string (*data_key_fn)();

}  // namespace sill::crypto_seam
