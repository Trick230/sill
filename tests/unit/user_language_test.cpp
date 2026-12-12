#include "core/user_language.h"

#include "test.h"

using namespace sill;

TEST(LanguageIsTheStartOfTheLocale) {
  CHECK(LanguageOf("", "", "pt_PT.UTF-8") == "pt");
  CHECK(LanguageOf("", "", "fil_PH") == "fil");
  CHECK(LanguageOf("", "", "en") == "en");
  CHECK(LanguageOf("", "", "sr@latin") == "sr");
  CHECK(LanguageOf("", "", "DE_de") == "de");
}

TEST(LanguageTakesTheFirstOneSet) {
  CHECK(LanguageOf("fr_FR", "de_DE", "pt_PT") == "fr");
  CHECK(LanguageOf("", "de_DE", "pt_PT") == "de");
  CHECK(LanguageOf("", "", "pt_PT") == "pt");
}

TEST(LanguageIsNothingWhenThereIsNone) {
  CHECK(LanguageOf("", "", "").empty());
  CHECK(LanguageOf("", "", "C").empty());
  CHECK(LanguageOf("", "", "POSIX").empty());
  CHECK(LanguageOf("", "", "x").empty());
  CHECK(LanguageOf("", "", "abcd_EF").empty());
  CHECK(LanguageOf("", "", "p1_PT").empty());
}
