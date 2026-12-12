#include "platform/shell.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "test.h"

using namespace sill;

TEST(UtcOffsetFollowsTheZone) {
  const char* before = getenv("TZ");
  const std::string saved = before ? before : "";
  setenv("TZ", "UTC", 1);
  tzset();
  CHECK(UtcOffsetSeconds() == 0);
  if (before) {
    setenv("TZ", saved.c_str(), 1);
  } else {
    unsetenv("TZ");
  }
  tzset();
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
