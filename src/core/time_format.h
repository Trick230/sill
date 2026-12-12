// Formats of time for strftime, without platform dependencies.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// The same format without its seconds: "%H:%M:%S" becomes "%H:%M".
std::string WithoutSeconds(std::string_view format);

}  // namespace sill
