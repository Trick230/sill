#include "platform/file.h"

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <ctime>

#include "core/utf.h"
#include "platform/linux/file_seam.h"

namespace sill {
namespace file_seam {

int (*link_fn)(const char*, const char*) = ::link;

}  // namespace file_seam

namespace {

constexpr off_t kMaxFileSize = 64 << 20;

bool IsDirectory(const std::string& path) {
  struct stat info{};
  return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool WriteAll(int fd, std::string_view data) {
  while (!data.empty()) {
    const ssize_t written = write(fd, data.data(), data.size());
    if (written < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    data.remove_prefix(static_cast<size_t>(written));
  }
  return true;
}

// Writes everything and closes, reporting a failed close too.
bool WriteAndClose(int fd, std::string_view data, bool flush) {
  bool ok = WriteAll(fd, data);
  if (ok && flush) ok = fsync(fd) == 0;
  if (close(fd) != 0) ok = false;
  return ok;
}

bool WriteWith(const std::wstring& path, std::string_view data, int flags) {
  const int fd = open(ToUtf8(path).c_str(), flags | O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
  return fd >= 0 && WriteAndClose(fd, data, false);
}

std::string DirectoryOf(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return ".";
  return slash == 0 ? "/" : path.substr(0, slash);
}

bool SyncDirectory(const std::string& path) {
  const int fd = open(DirectoryOf(path).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return false;
  const bool ok = fsync(fd) == 0;
  close(fd);
  return ok;
}

// Takes the descriptor of a folder and removes what is in it, never following links.
void EmptyFolder(int fd) {
  DIR* const dir = fdopendir(fd);
  if (!dir) {
    close(fd);
    return;
  }
  std::vector<std::string> names;
  while (const dirent* entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name != "." && name != "..") names.push_back(name);
  }
  for (const std::string& name : names) {
    struct stat info{};
    if (fstatat(dirfd(dir), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) continue;
    if (S_ISDIR(info.st_mode)) {
      const int sub =
          openat(dirfd(dir), name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
      if (sub >= 0) {
        fchmod(sub, 0700);  // a folder made read-only could not be emptied otherwise
        EmptyFolder(sub);
      }
      unlinkat(dirfd(dir), name.c_str(), AT_REMOVEDIR);
    } else {
      unlinkat(dirfd(dir), name.c_str(), 0);
    }
  }
  closedir(dir);
}

std::vector<std::wstring> Names(const std::wstring& folder, const std::wstring& pattern,
                                bool folders) {
  std::vector<std::wstring> names;
  DIR* const dir = opendir(ToUtf8(folder).c_str());
  if (!dir) return names;
  const std::string match = ToUtf8(pattern);
  while (const dirent* entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    struct stat info{};
    if (fstatat(dirfd(dir), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) continue;
    if (folders ? !S_ISDIR(info.st_mode)
                : (!S_ISREG(info.st_mode) || fnmatch(match.c_str(), name.c_str(), 0) != 0)) {
      continue;
    }
    names.push_back(FromUtf8(name));
  }
  closedir(dir);
  return names;
}

std::string ExecutableDir() {
  const std::string path = ToUtf8(ExecutablePath());
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

}  // namespace

std::optional<std::string> ReadWholeFile(const std::wstring& path) {
  const int fd = open(ToUtf8(path).c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  struct stat info{};
  if (fstat(fd, &info) != 0 || info.st_size < 0 || info.st_size > kMaxFileSize) {
    close(fd);
    return std::nullopt;
  }
  std::string data(static_cast<size_t>(info.st_size), '\0');
  size_t done = 0;
  while (done < data.size()) {
    const ssize_t read_now = read(fd, data.data() + done, data.size() - done);
    if (read_now < 0 && errno == EINTR) continue;
    if (read_now <= 0) break;
    done += static_cast<size_t>(read_now);
  }
  close(fd);
  if (done != data.size()) return std::nullopt;
  return data;
}

bool WriteFileAtomic(const std::wstring& path, std::string_view data) {
  const std::string target = ToUtf8(path);
  const std::string temp = target + ".tmp";
  const std::string backup = target + ".bak";
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) return false;
  const auto fail = [&temp] {
    unlink(temp.c_str());
    return false;
  };
  if (!WriteAndClose(fd, data, true)) return fail();
  if (unlink(backup.c_str()) != 0 && errno != ENOENT) return fail();
  // A first write has nothing to keep. Where links are refused, the old file is moved instead.
  bool moved = false;
  if (file_seam::link_fn(target.c_str(), backup.c_str()) != 0 && errno != ENOENT) {
    if (rename(target.c_str(), backup.c_str()) == 0) {
      moved = true;
    } else if (errno != ENOENT) {
      return fail();
    }
  }
  if (rename(temp.c_str(), target.c_str()) != 0) {
    // The old content goes back where it was, so that the file is never left missing.
    if (moved) rename(backup.c_str(), target.c_str());
    return fail();
  }
  // The new content is in place: a folder that cannot be flushed does not undo that.
  SyncDirectory(target);
  return true;
}

bool WriteCacheFile(const std::wstring& path, std::string_view data) {
  return WriteWith(path, data, O_TRUNC);
}

bool AppendFile(const std::wstring& path, std::string_view data) {
  return WriteWith(path, data, O_APPEND);
}

std::optional<uint64_t> FileAgeMs(const std::wstring& path) {
  struct stat info{};
  timespec now{};
  if (stat(ToUtf8(path).c_str(), &info) != 0 || clock_gettime(CLOCK_REALTIME, &now) != 0) {
    return std::nullopt;
  }
  const auto ms = [](const timespec& t) {
    return static_cast<int64_t>(t.tv_sec) * 1'000 + t.tv_nsec / 1'000'000;
  };
  const int64_t age = ms(now) - ms(info.st_mtim);
  return age > 0 ? static_cast<uint64_t>(age) : 0;
}

void EraseFile(const std::wstring& path) {
  const std::string target = ToUtf8(path);
  unlink(target.c_str());
  unlink((target + ".bak").c_str());
}

bool DeleteOneFile(const std::wstring& path) {
  return unlink(ToUtf8(path).c_str()) == 0 || errno == ENOENT;
}

bool RemoveEmptyFolder(const std::wstring& path) { return rmdir(ToUtf8(path).c_str()) == 0; }

bool EnsureDirectory(const std::wstring& path) {
  const std::string target = ToUtf8(path);
  if (target.empty()) return false;
  for (size_t slash = target.find('/', 1); slash != std::string::npos;
       slash = target.find('/', slash + 1)) {
    mkdir(target.substr(0, slash).c_str(), 0700);
  }
  mkdir(target.c_str(), 0700);
  return IsDirectory(target);
}

void EraseFolder(const std::wstring& path) {
  const std::string target = ToUtf8(path);
  struct stat info{};
  if (lstat(target.c_str(), &info) != 0) return;
  // Not what a link leads to.
  if (S_ISLNK(info.st_mode)) {
    unlink(target.c_str());
    return;
  }
  if (!S_ISDIR(info.st_mode)) return;
  const int fd = open(target.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd >= 0) EmptyFolder(fd);
  rmdir(target.c_str());
}

std::vector<std::wstring> FilesIn(const std::wstring& folder, const std::wstring& pattern) {
  return Names(folder, pattern, false);
}

std::vector<std::wstring> FoldersIn(const std::wstring& folder) { return Names(folder, L"", true); }

// Waits for the user's choice of unzip tool. Whatever is used must keep every entry inside
// `folder` (no "..", no absolute names, no links out): a zip-slip guard.
bool Unzip(const std::wstring&, const std::wstring&) { return false; }

std::wstring ExecutablePath() {
  std::string path(4'096, '\0');
  const ssize_t length = readlink("/proc/self/exe", path.data(), path.size());
  if (length <= 0) return {};
  path.resize(static_cast<size_t>(length));
  return FromUtf8(path);
}

std::wstring DefaultDataDir() {
  const std::string portable = ExecutableDir() + "/data";
  if (IsDirectory(portable)) return FromUtf8(portable);
  const char* const xdg = std::getenv("XDG_DATA_HOME");
  if (xdg && xdg[0] == '/') return FromUtf8(std::string(xdg) + "/sill");
  const char* const home = std::getenv("HOME");
  if (home && home[0]) return FromUtf8(std::string(home) + "/.local/share/sill");
  return FromUtf8(portable);
}

}  // namespace sill
