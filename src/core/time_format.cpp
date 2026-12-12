#include "core/time_format.h"

namespace sill {

std::string WithoutSeconds(std::string_view format) {
  std::string out;
  for (size_t i = 0; i < format.size(); ++i) {
    if (format[i] != '%' || i + 1 == format.size()) {
      out += format[i];
      continue;
    }
    const char code = format[++i];
    if (code == 'T') {
      out += "%H:%M";
    } else if (code == 'r') {
      out += "%I:%M %p";
    } else if (code == 'S') {
      // The separator before the seconds goes with them.
      if (!out.empty() && (out.back() == ':' || out.back() == '.')) out.pop_back();
    } else {
      out += '%';
      out += code;
    }
  }
  return out;
}

}  // namespace sill
