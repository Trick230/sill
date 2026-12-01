#include "core/site_zoom.h"

#include <cmath>
#include <cstdlib>

#include "core/utf.h"

namespace sill {
namespace {

constexpr double kLeast = 0.25;
constexpr double kMost = 5;
constexpr double kSame = 0.005;

}  // namespace

double SiteZoom::Of(const std::wstring& host) const {
  const auto it = factors_.find(host);
  return it == factors_.end() ? 1 : it->second;
}

bool SiteZoom::Set(const std::wstring& host, double factor) {
  if (host.empty() || factor < kLeast - kSame || factor > kMost + kSame) return false;
  if (std::abs(Of(host) - factor) < kSame) return false;
  if (std::abs(factor - 1) < kSame) {
    factors_.erase(host);
  } else {
    factors_[host] = factor;
  }
  return true;
}

std::string SiteZoom::Encode() const {
  std::string out;
  for (const auto& [host, factor] : factors_) {
    out += std::to_string(std::lround(factor * 100)) + " " + ToUtf8(host) + "\n";
  }
  return out;
}

SiteZoom SiteZoom::Decode(std::string_view data) {
  SiteZoom zoom;
  while (!data.empty()) {
    const size_t end = data.find('\n');
    const std::string line(data.substr(0, end));
    data.remove_prefix(end == std::string_view::npos ? data.size() : end + 1);
    char* rest = nullptr;
    const long percent = std::strtol(line.c_str(), &rest, 10);
    if (rest == line.c_str() || *rest != ' ') continue;
    zoom.Set(FromUtf8(rest + 1), static_cast<double>(percent) / 100);
  }
  return zoom;
}

}  // namespace sill
