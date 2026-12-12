#include "core/firefox_profile.h"

#include <string>

#include "test.h"

using namespace sill;

namespace {

bool Is(const FirefoxProfile& profile, const char* path, bool relative) {
  return profile.path == path && profile.is_relative == relative;
}

}  // namespace

TEST(FirefoxProfilesEmpty) {
  CHECK(FirefoxProfiles("").empty());
  CHECK(FirefoxProfiles("garbage\n[General]\nStartWithLastProfile=1\n").empty());
}

TEST(FirefoxProfilesInstallMatch) {
  const auto out = FirefoxProfiles(
      "[Profile0]\nName=old\nIsRelative=1\nPath=Profiles/old.default\nDefault=1\n\n"
      "[Profile1]\nName=rel\nIsRelative=1\nPath=Profiles/abc.default-release\n\n"
      "[Install4F96D1932A9F858E]\nDefault=Profiles/abc.default-release\nLocked=1\n");
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(Is(out[0], "Profiles/abc.default-release", true));  // the install wins over Default=1
  CHECK(Is(out[1], "Profiles/old.default", true));
}

TEST(FirefoxProfilesInstallTakesIsRelativeOfTheProfile) {
  const auto out = FirefoxProfiles(
      "[Profile0]\nIsRelative=0\nPath=/data/ff/main\n\n[Install1]\nDefault=/data/ff/main\n");
  CHECK(out.size() == 1);
  if (out.size() != 1) return;
  CHECK(Is(out[0], "/data/ff/main", false));
}

TEST(FirefoxProfilesSeveralInstalls) {
  const auto out = FirefoxProfiles(
      "[Install1]\nDefault=Profiles/one\n[Install2]\nDefault=Profiles/two\n"
      "[Profile0]\nPath=Profiles/two\nIsRelative=1\n[Profile1]\nPath=Profiles/one\nIsRelative=1\n"
      "[Install3]\nDefault=Profiles/one\n");
  CHECK(out.size() == 2);  // no duplicates
  if (out.size() != 2) return;
  CHECK(Is(out[0], "Profiles/one", true));
  CHECK(Is(out[1], "Profiles/two", true));
}

TEST(FirefoxProfilesInstallWithoutProfile) {
  const auto out =
      FirefoxProfiles("[Install1]\nDefault=Profiles/x\n[Install2]\nDefault=C:\\ff\\y\n");
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(Is(out[0], "Profiles/x", true));
  CHECK(Is(out[1], "C:\\ff\\y", false));  // absolute
}

TEST(FirefoxProfilesAbsolute) {
  const auto out = FirefoxProfiles("[Profile0]\nIsRelative=0\nPath=/home/me/ff\n");
  CHECK(out.size() == 1);
  if (out.size() != 1) return;
  CHECK(Is(out[0], "/home/me/ff", false));
}

TEST(FirefoxProfilesDefaultFlagThenFileOrder) {
  const auto out = FirefoxProfiles(
      "[Profile0]\nPath=a\n[Profile1]\nPath=b\nDefault=1\n[Profile2]\nPath=c\nDefault=0\n");
  CHECK(out.size() == 3);
  if (out.size() != 3) return;
  CHECK(Is(out[0], "b", true));  // IsRelative missing counts as relative
  CHECK(Is(out[1], "a", true));
  CHECK(Is(out[2], "c", true));
}

TEST(FirefoxProfilesNoInstallNoDefault) {
  const auto out = FirefoxProfiles("[Profile0]\nPath=first\n[Profile1]\nPath=second\n");
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(out[0].path == "first");
  CHECK(out[1].path == "second");
}

TEST(FirefoxProfilesCrlfBomSpacesComments) {
  const auto out = FirefoxProfiles(
      "\xEF\xBB\xBF; a comment\r\n# another\r\n  [Profile0]  \r\n  Name = x \r\n"
      " IsRelative = 1 \r\n Path = Profiles/my profile \r\n Default = 1 \r\n"
      "; Path=Profiles/commented\r\nPath-less=1\r\n");
  CHECK(out.size() == 1);
  if (out.size() != 1) return;
  CHECK(Is(out[0], "Profiles/my profile", true));
}

TEST(FirefoxProfilesDropsParentFolders) {
  const auto out = FirefoxProfiles(
      "[Profile0]\nIsRelative=1\nPath=../evil\n[Profile1]\nIsRelative=1\nPath=a\\..\\b\n"
      "[Profile2]\nIsRelative=1\nPath=..hidden\n[Profile3]\nIsRelative=0\nPath=/x/../y\n"
      "[Install1]\nDefault=../../etc\n");
  CHECK(out.size() == 2);
  if (out.size() != 2) return;
  CHECK(Is(out[0], "..hidden", true));  // only a whole ".." component is refused
  CHECK(Is(out[1], "/x/../y", false));  // an absolute path is the user's own choice
}

TEST(FirefoxProfilesDropsAbsoluteThatIsNot) {
  const auto out = FirefoxProfiles(
      "[Profile0]\nIsRelative=0\nPath=../x\n[Profile1]\nIsRelative=0\nPath=foo\n"
      "[Install1]\nDefault=foo\n");
  CHECK(out.empty());
}

TEST(FirefoxProfilesMissingKeys) {
  const auto out =
      FirefoxProfiles("[Profile0]\nName=nopath\n[Profile1]\nPath=\n[Install1]\nLocked=1\n");
  CHECK(out.empty());
}
