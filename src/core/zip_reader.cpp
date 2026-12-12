#include "core/zip_reader.h"

#include <zlib.h>

#include <unordered_set>

namespace sill {
namespace {

constexpr uint32_t kEndSignature = 0x06054b50;
constexpr uint32_t kCentralSignature = 0x02014b50;
constexpr uint32_t kLocalSignature = 0x04034b50;
constexpr size_t kEndSize = 22;
constexpr size_t kCentralSize = 46;
constexpr size_t kLocalSize = 30;
constexpr size_t kMostComment = 65'535;
// Encrypted (bit 0), strong encryption (bit 6) and masked headers (bit 13).
constexpr uint32_t kEncryptedFlags = 0x2041;
// Far past any real package: bounds the work and the path length one hostile name can cost.
constexpr size_t kMostNameBytes = 1024;
constexpr size_t kMostComponents = 64;

uint32_t U16(std::string_view data, size_t at) {
  return static_cast<uint8_t>(data[at]) |
         (static_cast<uint32_t>(static_cast<uint8_t>(data[at + 1])) << 8);
}

uint32_t U32(std::string_view data, size_t at) { return U16(data, at) | (U16(data, at + 2) << 16); }

bool ValidUtf8(std::string_view text) {
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<uint8_t>(text[i]);
    size_t extra = 0;
    uint32_t code = 0;
    uint32_t least = 0;
    if (lead < 0x80) {
      ++i;
      continue;
    }
    if (lead >= 0xC2 && lead <= 0xDF) {
      extra = 1, code = lead & 0x1Fu, least = 0x80;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
      extra = 2, code = lead & 0x0Fu, least = 0x800;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
      extra = 3, code = lead & 0x07u, least = 0x10000;
    } else {
      return false;
    }
    if (text.size() - i <= extra) return false;
    for (size_t k = 1; k <= extra; ++k) {
      const auto next = static_cast<uint8_t>(text[i + k]);
      if ((next & 0xC0) != 0x80) return false;
      code = (code << 6) | (next & 0x3Fu);
    }
    if (code < least || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
    i += extra + 1;
  }
  return true;
}

std::string LowerAscii(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  }
  return out;
}

// Names that Windows treats as devices, with or without an extension.
bool IsDeviceName(std::string_view component) {
  std::string_view base = component.substr(0, component.find('.'));
  while (!base.empty() && base.back() == ' ') base.remove_suffix(1);
  const std::string name = LowerAscii(base);
  if (name == "con" || name == "prn" || name == "aux" || name == "nul" || name == "conin$" ||
      name == "conout$") {
    return true;
  }
  if (name.size() == 4 && (name.starts_with("com") || name.starts_with("lpt")) && name[3] >= '1' &&
      name[3] <= '9') {
    return true;
  }
  // COM and LPT with a superscript 1, 2 or 3 (UTF-8 C2 B9, C2 B2, C2 B3).
  if (name.size() == 5 && (name.starts_with("com") || name.starts_with("lpt")) &&
      static_cast<uint8_t>(name[3]) == 0xC2) {
    const auto digit = static_cast<uint8_t>(name[4]);
    return digit == 0xB9 || digit == 0xB2 || digit == 0xB3;
  }
  return false;
}

bool SafeComponent(std::string_view component) {
  if (component.empty() || component == "." || component == "..") return false;
  if (component.back() == '.' || component.back() == ' ') return false;
  for (const char c : component) {
    if (static_cast<uint8_t>(c) < 0x20 ||
        std::string_view("<>:\"|?*\\").find(c) != std::string_view::npos) {
      return false;
    }
  }
  return !IsDeviceName(component);
}

// The single zip-slip guard: a relative path made of safe components. A folder ends with '/'.
bool SafeName(std::string_view name) {
  if (name.empty() || name.size() > kMostNameBytes || name.front() == '/' || !ValidUtf8(name)) {
    return false;
  }
  if (name.back() == '/') name.remove_suffix(1);
  size_t components = 0;
  while (true) {
    if (++components > kMostComponents) return false;
    const size_t slash = name.find('/');
    if (!SafeComponent(name.substr(0, slash))) return false;
    if (slash == std::string_view::npos) return true;
    name.remove_prefix(slash + 1);
  }
}

struct Entry {
  std::string_view name;
  uint32_t method = 0;
  uint32_t crc = 0;
  size_t packed_at = 0;
  size_t packed_size = 0;
  size_t size = 0;
  bool folder = false;
};

// The end record that reaches exactly the end of the data, looking from the back.
std::optional<size_t> FindEnd(std::string_view zip) {
  if (zip.size() < kEndSize) return std::nullopt;
  const size_t last = zip.size() - kEndSize;
  const size_t first = last > kMostComment ? last - kMostComment : 0;
  for (size_t at = last + 1; at-- > first;) {
    if (U32(zip, at) == kEndSignature && at + kEndSize + U16(zip, at + 20) == zip.size()) return at;
  }
  return std::nullopt;
}

std::optional<std::vector<Entry>> ReadDirectory(std::string_view zip, const ZipLimits& limits) {
  const auto end = FindEnd(zip);
  if (!end) return std::nullopt;
  const size_t at = *end;
  const uint32_t disk = U16(zip, at + 4);
  const uint32_t directory_disk = U16(zip, at + 6);
  const uint32_t on_disk = U16(zip, at + 8);
  const uint32_t count = U16(zip, at + 10);
  const uint32_t directory_size = U32(zip, at + 12);
  const uint32_t directory_at = U32(zip, at + 16);
  // Only a saturated field means that ZIP64 would be needed.
  if (disk != 0 || directory_disk != 0 || on_disk != count || count == 0xFFFF ||
      directory_size == 0xFFFFFFFF || directory_at == 0xFFFFFFFF) {
    return std::nullopt;
  }
  if (count > limits.most_files) return std::nullopt;
  const uint64_t directory_end = uint64_t{directory_at} + directory_size;
  if (directory_end > at) return std::nullopt;

  std::vector<Entry> entries;
  entries.reserve(count);
  std::unordered_set<std::string> seen;
  uint64_t total = 0;
  size_t pos = directory_at;
  for (uint32_t i = 0; i < count; ++i) {
    if (directory_end - pos < kCentralSize || U32(zip, pos) != kCentralSignature) {
      return std::nullopt;
    }
    Entry entry;
    const uint32_t flags = U16(zip, pos + 8);
    entry.method = U16(zip, pos + 10);
    entry.crc = U32(zip, pos + 16);
    const uint32_t packed = U32(zip, pos + 20);
    const uint32_t size = U32(zip, pos + 24);
    const uint32_t name_size = U16(zip, pos + 28);
    const uint64_t more = uint64_t{U16(zip, pos + 30)} + U16(zip, pos + 32);
    const uint32_t start_disk = U16(zip, pos + 34);
    const uint32_t local_at = U32(zip, pos + 42);
    if ((flags & kEncryptedFlags) != 0 || (entry.method != 0 && entry.method != 8) ||
        start_disk != 0 || packed == 0xFFFFFFFF || size == 0xFFFFFFFF || local_at == 0xFFFFFFFF) {
      return std::nullopt;
    }
    if (directory_end - pos - kCentralSize < uint64_t{name_size} + more) return std::nullopt;
    entry.name = zip.substr(pos + kCentralSize, name_size);
    pos += kCentralSize + name_size + more;
    if (!SafeName(entry.name)) return std::nullopt;
    entry.folder = entry.name.back() == '/';
    if (entry.folder && size != 0) return std::nullopt;
    if (entry.method == 0 && packed != size) return std::nullopt;
    // Windows would overwrite a name that differs in case only.
    std::string_view key = entry.name;
    if (entry.folder) key.remove_suffix(1);
    if (!seen.insert(LowerAscii(key)).second) return std::nullopt;
    total += size;
    if (total > limits.most_bytes) return std::nullopt;

    // The local header and the data must lie before the directory, with the same name.
    if (local_at > directory_at || directory_at - local_at < kLocalSize ||
        U32(zip, local_at) != kLocalSignature || U16(zip, local_at + 26) != name_size ||
        zip.substr(local_at + kLocalSize, name_size) != entry.name) {
      return std::nullopt;
    }
    const uint64_t packed_at =
        uint64_t{local_at} + kLocalSize + name_size + U16(zip, local_at + 28);
    if (packed_at + packed > directory_at) return std::nullopt;
    entry.packed_at = static_cast<size_t>(packed_at);
    entry.packed_size = packed;
    entry.size = size;
    entries.push_back(entry);
  }
  if (pos != directory_end) return std::nullopt;
  return entries;
}

uint32_t Crc(std::string_view data) {
  return static_cast<uint32_t>(
      crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
}

bool Inflate(std::string_view packed, std::string& out) {
  z_stream stream{};
  if (inflateInit2(&stream, -15) != Z_OK) return false;
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.data()));
  stream.avail_in = static_cast<uInt>(packed.size());
  stream.next_out = reinterpret_cast<Bytef*>(out.data());
  stream.avail_out = static_cast<uInt>(out.size());
  int result = Z_OK;
  bool stuck = false;
  while (result == Z_OK && stream.avail_out > 0 && !stuck) {
    const uInt in_before = stream.avail_in;
    const uInt out_before = stream.avail_out;
    result = inflate(&stream, Z_NO_FLUSH);
    stuck = result == Z_OK && stream.avail_in == in_before && stream.avail_out == out_before;
  }
  bool ok = false;
  if (!stuck && result == Z_OK) {
    // The buffer is full: the stream must end right here, without one more byte.
    Bytef spare = 0;
    stream.next_out = &spare;
    stream.avail_out = 1;
    ok = inflate(&stream, Z_NO_FLUSH) == Z_STREAM_END && stream.avail_out == 1;
  } else {
    ok = !stuck && result == Z_STREAM_END && stream.avail_out == 0;
  }
  ok = ok && stream.avail_in == 0;
  inflateEnd(&stream);
  return ok;
}

}  // namespace

bool ReadZipEach(std::string_view zip, const ZipVisitor& visit, const ZipLimits& limits) {
  const auto entries = ReadDirectory(zip, limits);
  if (!entries) return false;
  for (const Entry& entry : *entries) {
    if (entry.folder) continue;
    const std::string_view packed = zip.substr(entry.packed_at, entry.packed_size);
    if (entry.method == 0) {
      if (Crc(packed) != entry.crc || !visit(entry.name, packed)) return false;
      continue;
    }
    // Freed at the end of the turn, before the next entry allocates.
    std::string data(entry.size, '\0');
    if (!Inflate(packed, data) || Crc(data) != entry.crc || !visit(entry.name, data)) return false;
  }
  return true;
}

std::optional<std::vector<ZipFile>> ReadZip(std::string_view zip, const ZipLimits& limits) {
  std::vector<ZipFile> files;
  const bool ok = ReadZipEach(
      zip,
      [&files](std::string_view name, std::string_view data) {
        files.push_back({std::string(name), std::string(data)});
        return true;
      },
      limits);
  if (!ok) return std::nullopt;
  return files;
}

}  // namespace sill
