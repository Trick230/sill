// Reads JSON, such as the manifests of extensions. Comments and what comes after the value are left
// out, as Chromium does.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

class Json {
 public:
  enum class Type { kNull, kBool, kNumber, kString, kArray, kObject };

  // Nothing when it is not JSON, or is too deep.
  static std::optional<Json> Parse(std::string_view text);

  Type type = Type::kNull;
  bool boolean = false;
  double number = 0;
  std::string string;
  std::vector<Json> array;
  std::map<std::string, Json> object;

  // A null one where there is none, all along the way.
  const Json& operator[](std::string_view name) const;
  bool Has(std::string_view name) const;
};

}  // namespace sill
