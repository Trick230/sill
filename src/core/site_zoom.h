// How much larger the pages of each site are shown. Kept as "percent host" lines.
#pragma once

#include <map>
#include <string>
#include <string_view>

namespace sill {

class SiteZoom {
 public:
  double Of(const std::wstring& host) const;
  // True when it changed.
  bool Set(const std::wstring& host, double factor);

  std::string Encode() const;
  static SiteZoom Decode(std::string_view data);

 private:
  std::map<std::wstring, double> factors_;  // only those that are not 1
};

}  // namespace sill
