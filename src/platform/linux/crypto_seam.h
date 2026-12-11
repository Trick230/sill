// Linux-only hooks that let tests run Protect and Unprotect without a keyring.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sill::crypto_seam {

struct KeyItem {
  std::string key_b64;  // empty when locked
  bool locked = false;
};

// Lists the data key items of the keyring without ever unlocking it; false is an error.
extern bool (*search_keys)(std::vector<KeyItem>* items);

// Saves a new data key item (base64 text) with the hex key id as an attribute; an item with the
// same id is replaced. False is an error.
extern bool (*store_key)(std::string_view key_b64, std::string_view id_hex);

// The lock that serializes making a key across processes; false when it cannot be taken.
extern bool (*lock_keys)();
extern void (*unlock_keys)();

// Forgets the key kept in memory.
void ResetKeyCache();

}  // namespace sill::crypto_seam
