#include "platform/shell.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "test.h"

using namespace sill;

TEST(UtcOffsetFollowsTheZone) {
  setenv("TZ", "UTC", 1);
  tzset();
  CHECK(UtcOffsetSeconds() == 0);
}

TEST(UnixNowIsTheClock) {
  const int64_t now = UnixNow();
  const int64_t other = static_cast<int64_t>(time(nullptr));
  CHECK(now >= other - 5 && now <= other + 5);
}

TEST(FileExistsSeesFiles) {
  char name[] = "/tmp/sill_shell_XXXXXX";
  const int fd = mkstemp(name);
  CHECK(fd >= 0);
  if (fd < 0) return;
  close(fd);
  const std::wstring path(name, name + sizeof(name) - 1);
  CHECK(FileExists(path));
  unlink(name);
  CHECK(!FileExists(path));
}

TEST(DownloadsFolderIsUnderHome) {
  setenv("HOME", "/tmp/sill_home", 1);
  unsetenv("XDG_DOWNLOAD_DIR");
  CHECK(!DownloadsFolder().empty());
}
