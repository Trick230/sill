#include "core/time_format.h"

namespace sill {

std::string WithoutSeconds(std::string_view format) {
  std::string out;
  for (size_t i = 0; i < format.size(); ++i) {
    if (format[i] != '%' || i + 1 == format.size()) {
      out += format[i];
      continue;
    }
    // %E and %O belong to the conversion after them.
    const bool modified = (format[i + 1] == 'E' || format[i + 1] == 'O') && i + 2 < format.size();
    const char code = format[i + (modified ? 2 : 1)];
    const size_t length = modified ? 3 : 2;
    if (code == 'T' && !modified) {
      out += "%H:%M";
    } else if (code == 'r' && !modified) {
      out += "%I:%M %p";
    } else if (code == 'S') {
      if (!out.empty() && (out.back() == ':' || out.back() == '.')) {
        // The separator before the seconds goes with them.
        out.pop_back();
      } else {
        // So does the word after them ("%S秒"), and the space before.
        while (!out.empty() && out.back() == ' ') out.pop_back();
        size_t end = i + length;
        while (end < format.size() && format[end] != '%' && format[end] != ' ') ++end;
        i = end - 1;
        continue;
      }
    } else {
      out.append(format.substr(i, length));
    }
    i += length - 1;
  }
  return out;
}

}  // namespace sill
