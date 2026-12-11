// Extensions of the stores: their pages, their packages (CRX3) and their manifests.
#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.h"

namespace sill {

struct StoreItem {
  enum class Store { kChrome, kEdge };
  Store store = Store::kChrome;
  std::string id;  // 32 letters from a to p
};

bool IsExtensionId(std::string_view id);
// What its icon is kept under, as those of sites are under their addresses.
std::wstring ExtensionIconKey(const std::string& id);

// The extension that a page of a store is about.
std::optional<StoreItem> StoreItemOf(std::wstring_view url);

// Where its package is, for an engine of this version; or, with a version of it, what tells of a
// newer one.
std::wstring PackageUrl(const StoreItem& item, const std::wstring& engine_version);
std::wstring UpdateUrl(const StoreItem& item, const std::wstring& engine_version,
                       const std::string& version);
// The version in the answer to the second, or empty.
std::string UpdateVersion(std::string_view xml);

// A key that signed a package, and what it signed besides what is in it.
struct PackageProof {
  std::string key;  // as X.509 writes it
  std::string signature;
};
struct Package {
  std::string id;                    // as it says itself, 16 bytes
  std::string signed_header;         // what is signed, with the zip after it
  std::vector<PackageProof> proofs;  // of RSA
  size_t zip = 0;                    // where that starts
};
std::optional<Package> ParsePackage(std::string_view data);

// The letters of the first 16 bytes of a hash.
std::string ExtensionIdOf(std::string_view hash);

// The manifest with a key, so that the extension keeps its id wherever it is loaded from.
std::string ManifestWithKey(std::string_view manifest, std::string_view key_base64);

// A key that an extension asks for. `key` is the code that Windows has for it.
struct ExtensionCommand {
  std::string name;
  std::string text;  // as it is written
  uint32_t key = 0;
  bool control = false;
  bool alt = false;
  bool shift = false;
};
// As a manifest writes it ("Ctrl+Shift+Y"); nothing when it is none that may be used.
std::optional<ExtensionCommand> ParseExtensionKeys(std::string_view text);
// The command that is the button of the extension.
inline constexpr char kActionCommand[] = "_execute_action";

// What is shown of an extension. `message` gives the text of a name in its language files.
struct ExtensionManifest {
  std::wstring name;
  std::wstring description;
  std::string version;
  int manifest_version = 0;
  std::string popup;                       // a path, or empty
  std::string options;                     // the same
  std::string side_panel;                  // the same, of the page beside the pages
  bool worker = false;                     // it has one, which may hear of its button
  std::vector<ExtensionCommand> commands;  // that have keys
  std::string icon;                        // the one nearest to 32 pixels
  std::string default_locale;
  std::vector<std::wstring> abilities;  // what it can do that is worth saying
  std::set<std::string> rights;         // all that it asks for, as it is written
};
std::optional<ExtensionManifest> ReadManifest(std::string_view manifest, const Json& messages);

}  // namespace sill
