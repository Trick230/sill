#include "core/path.h"

#include "test.h"

using namespace sill;

TEST(JoinPathAddsSeparator) {
  const std::wstring joined = JoinPath(L"dir", L"a.txt");
  CHECK(joined == std::wstring(L"dir") + kPathSeparator + L"a.txt");
}

TEST(JoinPathKeepsSingleSeparator) {
  const std::wstring folder = std::wstring(L"dir") + kPathSeparator;
  CHECK(JoinPath(folder, L"a.txt") == folder + L"a.txt");
}

TEST(JoinPathEmptyFolder) { CHECK(JoinPath(L"", L"a.txt") == L"a.txt"); }
