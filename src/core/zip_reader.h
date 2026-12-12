// Reads zip files that are not trusted: nothing comes out unless every entry is sound and its name
// is safe to write under a folder on both systems.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct ZipFile {
  std::string name;  // '/' separators, relative
  std::string data;
};

struct ZipLimits {
  size_t most_files = 10'000;          // entries, folders included
  uint64_t most_bytes = 256ull << 20;  // all declared sizes together
};

// Called once per file, in order, with its data inflated. Return false to stop.
using ZipVisitor = std::function<bool(std::string_view name, std::string_view data)>;

// The whole directory of the zip is checked first, then the files are inflated one at a time, so
// nothing is handed over from a zip with a bad directory. False when anything is damaged,
// unsupported or unsafe, or when the visitor stops. Folders are skipped.
bool ReadZipEach(std::string_view zip, const ZipVisitor& visit, const ZipLimits& limits = {});

// The files of a zip, all in memory; nothing when anything in it is wrong.
std::optional<std::vector<ZipFile>> ReadZip(std::string_view zip, const ZipLimits& limits = {});

}  // namespace sill
