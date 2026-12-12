// The colours the Linux interface draws with: the light ones of ui/theme.cpp, as far as the address
// field needs them.
#pragma once

#include <cstdint>

namespace sill {

struct Color {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;
};

struct Theme {
  Color surface{0, 0, 0, 9};   // the address, in the row
  Color divider{0, 0, 0, 23};  // between the row and the page
  Color text{23, 23, 23, 255};
  Color text_faint{0, 0, 0, 72};    // there, but not asking for attention
  Color solid{255, 255, 255, 255};  // where nothing may show through
  Color field{255, 255, 255, 255};  // on a blank page
  Color field_border{226, 226, 226, 255};
  Color selection{0, 0, 0, 31};  // of text
};

inline constexpr Theme kTheme{};

}  // namespace sill
