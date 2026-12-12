// The language of the user, from the variables of the environment.
#pragma once

#include <string>
#include <string_view>

namespace sill {

// The first of these that is not empty wins; the language is two or three lower-case letters
// ("pt"), or nothing for "C", "POSIX" and what is not a language.
std::string LanguageOf(std::string_view lc_all, std::string_view lc_messages,
                       std::string_view lang);

}  // namespace sill
