// What a newer Sill is made of, as its signed list says.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

inline constexpr char kSillVersion[] = "0.1.0";

struct UpdateFile {
  std::string name;
  std::string hash;  // SHA-256, as 64 small hexadecimal digits
  size_t size = 0;
};
struct UpdateList {
  std::string version;
  std::vector<UpdateFile> files;
};
// Nothing unless all of it is as it should be: only files that Sill is made of, each once, and the
// program and what it needs among them.
std::optional<UpdateList> ParseUpdate(std::string_view text);

std::string ToHex(std::string_view data);

// Of numbers with points between them.
bool IsNewerVersion(const std::string& version, const std::string& than);

}  // namespace sill
