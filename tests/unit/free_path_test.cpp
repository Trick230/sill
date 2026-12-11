#include "core/free_path.h"

#include <set>

#include "test.h"

using namespace sill;

namespace {

std::wstring Pick(const std::wstring& path, std::set<std::wstring> used) {
  return FreePath(path, [&used](const std::wstring& other) { return used.contains(other); });
}

}  // namespace

TEST(FreePathKeepsFreeName) { CHECK(Pick(L"C:\\d\\a.zip", {}) == L"C:\\d\\a.zip"); }

TEST(FreePathNumbersTakenName) {
  CHECK(Pick(L"C:\\d\\a.zip", {L"C:\\d\\a.zip"}) == L"C:\\d\\a (2).zip");
  CHECK(Pick(L"C:\\d\\a.zip", {L"C:\\d\\a.zip", L"C:\\d\\a (2).zip"}) == L"C:\\d\\a (3).zip");
}

TEST(FreePathIgnoresDotInFolder) {
  CHECK(Pick(L"C:\\d.x\\a", {L"C:\\d.x\\a"}) == L"C:\\d.x\\a (2)");
  CHECK(Pick(L"/d.x/a", {L"/d.x/a"}) == L"/d.x/a (2)");
}

TEST(FreePathWithSlash) { CHECK(Pick(L"/d/a.tar.gz", {L"/d/a.tar.gz"}) == L"/d/a.tar (2).gz"); }
