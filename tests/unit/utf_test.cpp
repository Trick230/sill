#include "core/utf.h"

#include <string>

#include "test.h"

using namespace sill;

namespace {

// U+1F600 as its two UTF-16 units: one wchar_t per unit also where wchar_t is 32 bits.
const std::wstring kEmoji = {static_cast<wchar_t>(0xD83D), static_cast<wchar_t>(0xDE00)};
const std::wstring kLoneHigh = {static_cast<wchar_t>(0xD83D)};
const std::wstring kLoneLow = {static_cast<wchar_t>(0xDE00)};

}  // namespace

TEST(Utf8SizeOfAscii) {
  CHECK(Utf8Size(L"") == 0);
  CHECK(Utf8Size(L"abc") == 3);
}

TEST(Utf8SizeOfAccentsAndPairs) {
  CHECK(Utf8Size(L"\x00e9") == 2);
  CHECK(Utf8Size(L"a\x00e9\x20ac") == 6);
  CHECK(Utf8Size(kEmoji) == 4);
  CHECK(Utf8Size(L"a" + kEmoji + L"b") == 6);
}

TEST(Utf8SizeOfLoneSurrogatesIsTheReplacement) {
  CHECK(Utf8Size(kLoneHigh) == 3);
  CHECK(Utf8Size(kLoneLow) == 3);
  CHECK(Utf8Size(kLoneHigh + L"a") == 4);
  CHECK(Utf8Size(kLoneLow + kEmoji) == 7);
}

TEST(Utf8SizeMatchesToUtf8) {
  const std::wstring text = L"a\x00e9\x20ac" + kEmoji + kLoneHigh + L"z" + kLoneLow;
  CHECK(Utf8Size(text) == ToUtf8(text).size());
}

TEST(UnitsInCountsAscii) {
  CHECK(UnitsIn(L"abc", 0) == 0);
  CHECK(UnitsIn(L"abc", 2) == 2);
  CHECK(UnitsIn(L"abc", 3) == 3);
}

TEST(UnitsInKeepsAccentsWhole) {
  const std::wstring text = L"a\x00e9z";  // 1 + 2 + 1 bytes
  CHECK(UnitsIn(text, 1) == 1);
  CHECK(UnitsIn(text, 2) == 1);
  CHECK(UnitsIn(text, 3) == 2);
  CHECK(UnitsIn(text, 4) == 3);
}

TEST(UnitsInNeverStopsInsideAPair) {
  const std::wstring text = L"a" + kEmoji + L"b";  // 1 + 4 + 1 bytes
  CHECK(UnitsIn(text, 1) == 1);
  CHECK(UnitsIn(text, 2) == 1);
  CHECK(UnitsIn(text, 4) == 1);
  CHECK(UnitsIn(text, 5) == 3);
  CHECK(UnitsIn(text, 6) == 4);
}

TEST(UnitsInTakesALoneSurrogateAsThree) {
  const std::wstring text = kLoneHigh + L"a";  // 3 + 1 bytes
  CHECK(UnitsIn(text, 2) == 0);
  CHECK(UnitsIn(text, 3) == 1);
  CHECK(UnitsIn(text, 4) == 2);
}

TEST(UnitsInPastTheEndIsTheWholeText) {
  const std::wstring text = L"a" + kEmoji;
  CHECK(UnitsIn(text, 100) == text.size());
  CHECK(UnitsIn(L"", 5) == 0);
}
