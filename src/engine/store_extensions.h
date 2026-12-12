// The extensions of a store. Defined by the engine behind it.
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "engine/engine_store.h"

namespace sill {

enum class ExtensionChange { kDone, kMissing, kFailed };

// Whether the store can hold extensions.
bool HasExtensions(const StoreHandle& store);

// Adds the unpacked extension in folder. False when the call itself fails, and then done never
// runs. done gets nullopt when the engine refuses the extension.
bool AddExtension(const StoreHandle& store, const std::wstring& folder,
                  std::function<void(std::optional<std::string> id)> done);

// Both find the extension by id first: kMissing when there is none, or no list to look in.
// done may be empty.
void RemoveExtension(const StoreHandle& store, const std::string& id,
                     std::function<void(ExtensionChange)> done);
void EnableExtension(const StoreHandle& store, const std::string& id, bool enabled,
                     std::function<void(ExtensionChange)> done);

// The tracking prevention level of the store. False when the engine did not set it.
bool SetTracking(const StoreHandle& store, bool strict);

}  // namespace sill
