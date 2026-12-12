#include "core/user_language.h"

namespace sill {

std::string LanguageOf(std::string_view lc_all, std::string_view lc_messages,
                       std::string_view lang) {
  std::string_view value = lc_all;
  if (value.empty()) value = lc_messages;
  if (value.empty()) value = lang;
  value = value.substr(0, value.find_first_of("_.@"));
  if (value.size() < 2 || value.size() > 3) return {};
  std::string out;
  for (const char c : value) {
    if (c >= 'A' && c <= 'Z') {
      out += static_cast<char>(c - 'A' + 'a');
    } else if (c >= 'a' && c <= 'z') {
      out += c;
    } else {
      return {};
    }
  }
  return out;
}

}  // namespace sill
