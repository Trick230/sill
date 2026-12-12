#include "platform/file.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

#include "core/utf.h"
#include "platform/mapped_file.h"
#include "test.h"
#include "zip_builder.h"

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>

#include "platform/linux/file_seam.h"
#endif

using namespace sill;

namespace {

#ifdef _WIN32
constexpr wchar_t kSep = L'\\';
#else
constexpr wchar_t kSep = L'/';
#endif

std::wstring ToText(const std::filesystem::path& path) {
#ifdef _WIN32
  return path.wstring();
#else
  return FromUtf8(path.string());
#endif
}

// A fresh folder under the system temp folder, erased at the end.
class TempFolder {
 public:
  TempFolder() {
    std::error_code error;
    const std::filesystem::path base = std::filesystem::temp_directory_path(error);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    root_ = ToText(base) + kSep + L"sill_file_test_" + std::to_wstring(stamp);
    EnsureDirectory(root_);
  }
  TempFolder(const TempFolder&) = delete;
  TempFolder& operator=(const TempFolder&) = delete;
  ~TempFolder() { EraseFolder(root_); }

  std::wstring operator/(const std::wstring& name) const { return root_ + kSep + name; }

 private:
  std::wstring root_;
};

}  // namespace

TEST(FileReadMissing) {
  const TempFolder folder;
  CHECK(!ReadWholeFile(folder / L"none").has_value());
}

TEST(FileWriteAtomicKeepsBackup) {
  const TempFolder folder;
  const std::wstring path = folder / L"state.json";
  CHECK(WriteFileAtomic(path, "first"));
  CHECK(ReadWholeFile(path) == "first");
  CHECK(WriteFileAtomic(path, "second"));
  CHECK(ReadWholeFile(path) == "second");
  CHECK(ReadWholeFile(path + L".bak") == "first");
  CHECK(!ReadWholeFile(path + L".tmp").has_value());
}

TEST(FileAppend) {
  const TempFolder folder;
  const std::wstring path = folder / L"log.txt";
  CHECK(AppendFile(path, "a"));
  CHECK(AppendFile(path, "b"));
  CHECK(ReadWholeFile(path) == "ab");
  CHECK(WriteCacheFile(path, "c"));
  CHECK(ReadWholeFile(path) == "c");
}

TEST(FileAge) {
  const TempFolder folder;
  const std::wstring path = folder / L"age.txt";
  CHECK(!FileAgeMs(path).has_value());
  CHECK(WriteCacheFile(path, "x"));
  const std::optional<uint64_t> age = FileAgeMs(path);
  CHECK(age.has_value() && *age < 60'000);
}

TEST(FileEraseFileRemovesBackup) {
  const TempFolder folder;
  const std::wstring path = folder / L"a.json";
  CHECK(WriteFileAtomic(path, "1"));
  CHECK(WriteFileAtomic(path, "2"));
  EraseFile(path);
  CHECK(!ReadWholeFile(path).has_value());
  CHECK(!ReadWholeFile(path + L".bak").has_value());
}

TEST(FileFolders) {
  const TempFolder folder;
  const std::wstring nested = folder / L"a" + kSep + L"b" + kSep + L"c";
  CHECK(EnsureDirectory(nested));
  CHECK(EnsureDirectory(nested));
  CHECK(WriteCacheFile(folder / L"one.txt", "1"));
  CHECK(WriteCacheFile(folder / L"two.dat", "2"));
  const std::vector<std::wstring> files = FilesIn(folder / L"", L"*.txt");
  CHECK(files.size() == 1 && files[0] == L"one.txt");
  const std::vector<std::wstring> folders = FoldersIn(folder / L"");
  CHECK(folders.size() == 1 && folders[0] == L"a");
  EraseFolder(folder / L"a");
  CHECK(FoldersIn(folder / L"").empty());
}

TEST(FileMapped) {
  const TempFolder folder;
  const std::wstring path = folder / L"map.txt";
  CHECK(WriteCacheFile(path, "mapped text"));
  CHECK(MappedFile(path).view() == "mapped text");
  CHECK(MappedFile(folder / L"none").view().empty());
}

#ifndef _WIN32

TEST(FileAtomicMode) {
  const TempFolder folder;
  const std::wstring path = folder / L"mode.json";
  CHECK(WriteFileAtomic(path, "x"));
  struct stat info{};
  CHECK(stat(ToUtf8(path).c_str(), &info) == 0);
  CHECK((info.st_mode & 0777) == 0600);
}

namespace {

int RefuseLink(const char*, const char*) {
  errno = EPERM;
  return -1;
}

}  // namespace

TEST(FileAtomicWithoutLinks) {
  const TempFolder folder;
  const std::wstring path = folder / L"nolink.json";
  CHECK(WriteFileAtomic(path, "first"));
  file_seam::link_fn = RefuseLink;
  CHECK(WriteFileAtomic(path, "second"));
  file_seam::link_fn = ::link;
  CHECK(ReadWholeFile(path) == "second");
  CHECK(ReadWholeFile(path + L".bak") == "first");
  CHECK(!ReadWholeFile(path + L".tmp").has_value());
}

TEST(FileEraseFolderSkipsLinks) {
  const TempFolder folder;
  CHECK(EnsureDirectory(folder / L"outside"));
  CHECK(WriteCacheFile(folder / L"outside/keep.txt", "keep"));
  CHECK(EnsureDirectory(folder / L"tree/inner"));
  CHECK(WriteCacheFile(folder / L"tree/inner/x.txt", "x"));
  std::error_code error;
  std::filesystem::create_directory_symlink(ToUtf8(folder / L"outside"),
                                            ToUtf8(folder / L"tree/link"), error);
  CHECK(!error);
  EraseFolder(folder / L"tree");
  CHECK(FoldersIn(folder / L"").size() == 1);
  CHECK(ReadWholeFile(folder / L"outside/keep.txt") == "keep");
}

TEST(FileEraseFolderOnLink) {
  const TempFolder folder;
  CHECK(EnsureDirectory(folder / L"outside"));
  CHECK(WriteCacheFile(folder / L"outside/keep.txt", "keep"));
  std::error_code error;
  std::filesystem::create_directory_symlink(ToUtf8(folder / L"outside"), ToUtf8(folder / L"link"),
                                            error);
  CHECK(!error);
  EraseFolder(folder / L"link");
  CHECK(!std::filesystem::is_symlink(ToUtf8(folder / L"link"), error));
  CHECK(ReadWholeFile(folder / L"outside/keep.txt") == "keep");
}

#endif

TEST(FileWriteNewFileRefusesAnExistingFile) {
  const TempFolder folder;
  const std::wstring path = folder / L"new.txt";
  CHECK(WriteNewFile(path, "first"));
  CHECK(!WriteNewFile(path, "second"));
  CHECK(ReadWholeFile(path) == "first");
}

TEST(FileUnzipWritesNestedFiles) {
  const TempFolder folder;
  const std::string zip = ziptest::Zip({{.name = "top.txt", .data = "one"},
                                        {.name = "a/b/deep.txt", .data = "two"},
                                        {.name = "a/side.txt", .data = "three"}});
  CHECK(Unzip(zip, folder / L""));
  CHECK(ReadWholeFile(folder / L"top.txt") == "one");
  CHECK(ReadWholeFile(folder / (std::wstring(L"a") + kSep + L"b" + kSep + L"deep.txt")) == "two");
  CHECK(ReadWholeFile(folder / (std::wstring(L"a") + kSep + L"side.txt")) == "three");
}

TEST(FileUnzipFileAndFolderOfTheSameNameFail) {
  {
    const TempFolder folder;
    CHECK(!Unzip(ziptest::Zip({{.name = "a", .data = "1"}, {.name = "a/b", .data = "2"}}),
                 folder / L""));
  }
  {
    const TempFolder folder;
    CHECK(!Unzip(ziptest::Zip({{.name = "a/b", .data = "2"}, {.name = "a", .data = "1"}}),
                 folder / L""));
  }
}

#ifdef _WIN32
TEST(FileUnzipNamesThatDifferInCaseOnlyFail) {
  const TempFolder folder;
  // U+00C9 and U+00E9: the reader folds ASCII only, the file system folds more.
  CHECK(!Unzip(ziptest::Zip({{.name = "\xC3\x89", .data = "1"}, {.name = "\xC3\xA9", .data = "2"}}),
               folder / L""));
}
#else
TEST(FileWriteNewFileRefusesALink) {
  const TempFolder folder;
  CHECK(WriteNewFile(folder / L"target.txt", "keep"));
  std::error_code error;
  std::filesystem::create_symlink(ToUtf8(folder / L"target.txt"), ToUtf8(folder / L"link.txt"),
                                  error);
  CHECK(!error);
  CHECK(!WriteNewFile(folder / L"link.txt", "other"));
  CHECK(ReadWholeFile(folder / L"target.txt") == "keep");
}
#endif
