#include "core/update.h"

#include "test.h"

using namespace sill;

namespace {

const std::string kHash(64, 'a');

std::string List(const std::string& rest) { return "sill-update 1\n" + rest; }

}  // namespace

TEST(UpdatesAreReadWhole) {
  const auto list = ParseUpdate(
      List("0.2.0\nsill.exe\t" + kHash + "\t12\nWebView2Loader.dll\t" + kHash + "\t3\n"));
  CHECK(list && list->version == "0.2.0" && list->files.size() == 2);
  CHECK(list->files[0].name == "sill.exe" && list->files[0].size == 12);
  const std::string program = "sill.exe\t" + kHash + "\t12\nWebView2Loader.dll\t" + kHash + "\t3\n";
  for (const std::string& refused :
       {std::string(), std::string("other 1\n0.2.0\n") + program, List("0.2.0\n"),
        List("../0.2\n" + program), List("0..2\n" + program), List("0.2.0\n" + program + program),
        List("0.2.0\n" + program + "other.dll\t" + kHash + "\t1\n"),
        List("0.2.0\n" + program + "..\\LICENSE\t" + kHash + "\t1\n"),
        List("0.2.0\nLICENSE\t" + kHash + "\t1\n"), List("0.2.0\nsill.exe\tabc\t12\n"),
        List("0.2.0\nsill.exe\t" + kHash + "\t-1\n"), List("0.2.0\nsill.exe\t" + kHash + "\t0\n"),
        List("0.2.0\nsill.exe\t" + kHash + "\t12x\n"),
        List("0.2.0\nsill.exe\t" + kHash + "\t99999999999\n")}) {
    CHECK(!ParseUpdate(refused));
  }
}

TEST(VersionsAreCompared) {
  CHECK(IsNewerVersion("0.2.0", "0.1.9") && IsNewerVersion("0.10", "0.9") &&
        IsNewerVersion("1", "0.9.9"));
  CHECK(!IsNewerVersion("0.1.0", "0.1.0") && !IsNewerVersion("0.1", "0.1.0") &&
        !IsNewerVersion("0.0.9", "0.1.0"));
  CHECK(ToHex(std::string("\x01\xAF", 2)) == "01af");
}
