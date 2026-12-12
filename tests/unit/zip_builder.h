#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The test zips name only the fields that differ from a sound entry.
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"

namespace ziptest {

struct Item {
  std::string name;
  std::string data;
  int method = 0;
  std::optional<std::string> packed;  // the stored bytes, when not what the method makes of data
  uint32_t flags = 0;
  std::optional<uint32_t> crc;
  std::optional<uint32_t> size;
  std::optional<uint32_t> packed_size;
  std::optional<std::string> local_name;
  std::optional<uint32_t> local_at;  // the offset the directory gives for the local header
  std::string extra;
};

struct Shape {
  std::string comment;
  std::string before_end;  // between the directory and the end record
  std::optional<uint32_t> count;
  std::optional<uint32_t> directory_at;
  std::optional<uint32_t> directory_size;
  std::string after;  // behind the whole zip
};

inline uint32_t Crc(std::string_view data) {
  uint32_t crc = 0xFFFFFFFF;
  for (const char c : data) {
    crc ^= static_cast<uint8_t>(c);
    for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

inline void Put16(std::string& out, uint32_t value) {
  out += static_cast<char>(value & 0xFF);
  out += static_cast<char>((value >> 8) & 0xFF);
}

inline void Put32(std::string& out, uint32_t value) {
  Put16(out, value & 0xFFFF);
  Put16(out, value >> 16);
}

// Raw deflate with one stored block.
inline std::string StoredBlock(std::string_view data, bool last = true) {
  std::string out(1, last ? '\x01' : '\x00');
  Put16(out, static_cast<uint32_t>(data.size()));
  Put16(out, ~static_cast<uint32_t>(data.size()) & 0xFFFF);
  return out + std::string(data);
}

inline std::string Zip(const std::vector<Item>& items, const Shape& shape = {}) {
  std::string out;
  std::string directory;
  for (const Item& item : items) {
    const std::string packed =
        item.packed ? *item.packed : (item.method == 8 ? StoredBlock(item.data) : item.data);
    const uint32_t crc = item.crc ? *item.crc : Crc(item.data);
    const uint32_t size = item.size ? *item.size : static_cast<uint32_t>(item.data.size());
    const uint32_t packed_size =
        item.packed_size ? *item.packed_size : static_cast<uint32_t>(packed.size());
    const std::string& local_name = item.local_name ? *item.local_name : item.name;
    const auto offset = static_cast<uint32_t>(out.size());
    Put32(out, 0x04034b50);
    Put16(out, 20);
    Put16(out, item.flags);
    Put16(out, static_cast<uint32_t>(item.method));
    Put32(out, 0);
    Put32(out, crc);
    Put32(out, packed_size);
    Put32(out, size);
    Put16(out, static_cast<uint32_t>(local_name.size()));
    Put16(out, static_cast<uint32_t>(item.extra.size()));
    out += local_name + item.extra + packed;

    Put32(directory, 0x02014b50);
    Put16(directory, 20);
    Put16(directory, 20);
    Put16(directory, item.flags);
    Put16(directory, static_cast<uint32_t>(item.method));
    Put32(directory, 0);
    Put32(directory, crc);
    Put32(directory, packed_size);
    Put32(directory, size);
    Put16(directory, static_cast<uint32_t>(item.name.size()));
    Put16(directory, static_cast<uint32_t>(item.extra.size()));
    Put16(directory, 0);
    Put16(directory, 0);
    Put16(directory, 0);
    Put32(directory, 0);
    Put32(directory, item.local_at ? *item.local_at : offset);
    directory += item.name + item.extra;
  }
  const auto directory_at = static_cast<uint32_t>(out.size());
  out += directory + shape.before_end;
  const uint32_t count = shape.count ? *shape.count : static_cast<uint32_t>(items.size());
  Put32(out, 0x06054b50);
  Put16(out, 0);
  Put16(out, 0);
  Put16(out, count);
  Put16(out, count);
  Put32(out,
        shape.directory_size ? *shape.directory_size : static_cast<uint32_t>(directory.size()));
  Put32(out, shape.directory_at ? *shape.directory_at : directory_at);
  Put16(out, static_cast<uint32_t>(shape.comment.size()));
  return out + shape.comment + shape.after;
}

}  // namespace ziptest
