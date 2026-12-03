#include "core/update.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>

#include "core/records.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-update 1";
constexpr std::string_view kNames[] = {"sill.exe", "WebView2Loader.dll", "LICENSE"};
constexpr size_t kMostSize = 64u << 20;
constexpr size_t kHashDigits = 64;

bool IsVersion(std::string_view text) {
  constexpr size_t kMostLength = 32;
  return !text.empty() && text.size() <= kMostLength && text.front() != '.' && text.back() != '.' &&
         !text.contains("..") && text.find_first_not_of("0123456789.") == std::string_view::npos;
}

}  // namespace

std::optional<UpdateList> ParseUpdate(std::string_view text) {
  if (TakeField(text, '\n') != kHeader) return std::nullopt;
  UpdateList out;
  out.version = TakeField(text, '\n');
  if (!IsVersion(out.version)) return std::nullopt;
  while (!text.empty()) {
    std::string_view line = TakeField(text, '\n');
    UpdateFile file;
    file.name = TakeField(line, '\t');
    file.hash = TakeField(line, '\t');
    const auto [end, error] = std::from_chars(line.data(), line.data() + line.size(), file.size);
    if (error != std::errc() || end != line.data() + line.size() || file.size == 0 ||
        file.size > kMostSize || file.hash.size() != kHashDigits ||
        file.hash.find_first_not_of("0123456789abcdef") != std::string::npos ||
        std::ranges::find(kNames, file.name) == std::end(kNames) ||
        std::ranges::find(out.files, file.name, &UpdateFile::name) != out.files.end()) {
      return std::nullopt;
    }
    out.files.push_back(std::move(file));
  }
  for (const std::string_view needed : {kNames[0], kNames[1]}) {
    if (std::ranges::find(out.files, needed, &UpdateFile::name) == out.files.end()) {
      return std::nullopt;
    }
  }
  return out;
}

std::string ToHex(std::string_view data) {
  constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (const char c : data) {
    const auto byte = static_cast<unsigned char>(c);
    out += kDigits[byte >> 4];
    out += kDigits[byte & 15];
  }
  return out;
}

bool IsNewerVersion(const std::string& version, const std::string& than) {
  const auto parts = [](const std::string& text) {
    std::vector<long> out;
    for (size_t from = 0; from <= text.size();) {
      const size_t end = std::min(text.find('.', from), text.size());
      out.push_back(std::strtol(text.substr(from, end - from).c_str(), nullptr, 10));
      from = end + 1;
    }
    while (out.size() > 1 && out.back() == 0) out.pop_back();  // 1.0 is 1
    return out;
  };
  return parts(version) > parts(than);
}

}  // namespace sill
