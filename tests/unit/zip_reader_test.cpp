#include "core/zip_reader.h"

#include <optional>

#include "test.h"

// The test zips name only the fields that differ from a sound entry.
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"

using namespace sill;

namespace {

struct Item {
  std::string name;
  std::string data;
  int method = 0;
  std::optional<std::string> packed;  // the stored bytes, when not what the method makes of data
  uint32_t flags = 0;
  std::optional<uint32_t> crc;
  std::optional<uint32_t> size;
  std::optional<uint32_t> packed_size;
  std::optional<std::string> local_name;
  std::string extra;
};

struct Shape {
  std::string comment;
  std::string before_end;  // between the directory and the end record
  std::optional<uint32_t> count;
  std::string after;  // behind the whole zip
};

uint32_t Crc(std::string_view data) {
  uint32_t crc = 0xFFFFFFFF;
  for (const char c : data) {
    crc ^= static_cast<uint8_t>(c);
    for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

void Put16(std::string& out, uint32_t value) {
  out += static_cast<char>(value & 0xFF);
  out += static_cast<char>((value >> 8) & 0xFF);
}

void Put32(std::string& out, uint32_t value) {
  Put16(out, value & 0xFFFF);
  Put16(out, value >> 16);
}

// Raw deflate with one stored block.
std::string StoredBlock(std::string_view data, bool last = true) {
  std::string out(1, last ? '\x01' : '\x00');
  Put16(out, static_cast<uint32_t>(data.size()));
  Put16(out, ~static_cast<uint32_t>(data.size()) & 0xFFFF);
  return out + std::string(data);
}

std::string Zip(const std::vector<Item>& items, const Shape& shape = {}) {
  std::string out;
  std::string directory;
  for (const Item& item : items) {
    const std::string packed =
        item.packed ? *item.packed : (item.method == 8 ? StoredBlock(item.data) : item.data);
    const uint32_t crc = item.crc ? *item.crc : Crc(item.data);
    const uint32_t size = item.size ? *item.size : static_cast<uint32_t>(item.data.size());
    const uint32_t packed_size =
        item.packed_size ? *item.packed_size : static_cast<uint32_t>(packed.size());
    const std::string& local_name = item.local_name ? *item.local_name : item.name;
    const auto offset = static_cast<uint32_t>(out.size());
    Put32(out, 0x04034b50);
    Put16(out, 20);
    Put16(out, item.flags);
    Put16(out, static_cast<uint32_t>(item.method));
    Put32(out, 0);
    Put32(out, crc);
    Put32(out, packed_size);
    Put32(out, size);
    Put16(out, static_cast<uint32_t>(local_name.size()));
    Put16(out, static_cast<uint32_t>(item.extra.size()));
    out += local_name + item.extra + packed;

    Put32(directory, 0x02014b50);
    Put16(directory, 20);
    Put16(directory, 20);
    Put16(directory, item.flags);
    Put16(directory, static_cast<uint32_t>(item.method));
    Put32(directory, 0);
    Put32(directory, crc);
    Put32(directory, packed_size);
    Put32(directory, size);
    Put16(directory, static_cast<uint32_t>(item.name.size()));
    Put16(directory, static_cast<uint32_t>(item.extra.size()));
    Put16(directory, 0);
    Put16(directory, 0);
    Put16(directory, 0);
    Put32(directory, 0);
    Put32(directory, offset);
    directory += item.name + item.extra;
  }
  const auto directory_at = static_cast<uint32_t>(out.size());
  out += directory + shape.before_end;
  const uint32_t count = shape.count ? *shape.count : static_cast<uint32_t>(items.size());
  Put32(out, 0x06054b50);
  Put16(out, 0);
  Put16(out, 0);
  Put16(out, count);
  Put16(out, count);
  Put32(out, static_cast<uint32_t>(directory.size()));
  Put32(out, directory_at);
  Put16(out, static_cast<uint32_t>(shape.comment.size()));
  return out + shape.comment + shape.after;
}

bool Fails(const std::vector<Item>& items, const ZipLimits& limits = {}) {
  return !ReadZip(Zip(items), limits).has_value();
}

bool NameFails(const std::string& name) { return Fails({{.name = name, .data = "x"}}); }

}  // namespace

TEST(ZipStoredRoundTrip) {
  const auto files =
      ReadZip(Zip({{.name = "a.js", .data = "one"}, {.name = "d/b.txt", .data = ""}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 2);
  CHECK((*files)[0].name == "a.js" && (*files)[0].data == "one");
  CHECK((*files)[1].name == "d/b.txt" && (*files)[1].data.empty());
}

TEST(ZipDeflateRoundTrip) {
  const auto files = ReadZip(
      Zip({{.name = "a", .data = "hello", .method = 8},
           {.name = "b", .data = "a", .method = 8, .packed = std::string("\x4B\x04\x00", 3)},
           {.name = "c", .data = "", .method = 8, .packed = std::string("\x03\x00", 2)}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 3);
  CHECK((*files)[0].data == "hello");
  CHECK((*files)[1].data == "a");
  CHECK((*files)[2].data.empty());
}

TEST(ZipDataDescriptorFlagAllowed) {
  CHECK(ReadZip(Zip({{.name = "a", .data = "x", .flags = 8}})).has_value());
}

TEST(ZipVisitorSeesFilesInOrderAndCanStop) {
  const std::string zip = Zip({{.name = "a", .data = "1"}, {.name = "b", .data = "2"}});
  std::string seen;
  CHECK(ReadZipEach(zip, [&seen](std::string_view name, std::string_view) {
    seen += name;
    return true;
  }));
  CHECK(seen == "ab");
  seen.clear();
  CHECK(!ReadZipEach(zip, [&seen](std::string_view name, std::string_view) {
    seen += name;
    return false;
  }));
  CHECK(seen == "a");
}

TEST(ZipBadDirectoryHandsOverNothing) {
  std::string zip = Zip({{.name = "a", .data = "1"}, {.name = "../b", .data = "2"}});
  int calls = 0;
  CHECK(!ReadZipEach(zip, [&calls](std::string_view, std::string_view) {
    ++calls;
    return true;
  }));
  CHECK(calls == 0);
}

TEST(ZipFoldersAndMetadataAreFine) {
  const auto files = ReadZip(Zip({{.name = "dir/"},
                                  {.name = "_metadata/"},
                                  {.name = "_metadata/verified_contents.json", .data = "{}"},
                                  {.name = "dir/a", .data = "x"}}));
  CHECK(files.has_value());
  if (!files) return;
  CHECK(files->size() == 2);
  CHECK((*files)[0].name == "_metadata/verified_contents.json");
  CHECK((*files)[1].name == "dir/a");
}

TEST(ZipFolderWithDataFails) { CHECK(Fails({{.name = "dir/", .data = "x"}})); }

TEST(ZipEmptyZip) {
  const auto files = ReadZip(Zip({}));
  CHECK(files.has_value() && files->empty());
}

TEST(ZipCrcMismatch) { CHECK(Fails({{.name = "a", .data = "abc", .crc = 1}})); }

TEST(ZipTruncated) {
  const std::string zip = Zip({{.name = "a", .data = "abc"}});
  CHECK(ReadZip(zip).has_value());
  CHECK(!ReadZip(zip.substr(0, zip.size() - 1)).has_value());
  CHECK(!ReadZip(zip.substr(0, 10)).has_value());
  CHECK(!ReadZip("").has_value());
}

TEST(ZipPackedSizePastDirectoryFails) {
  CHECK(Fails({{.name = "a", .data = "abc", .packed_size = 50}}));
}

TEST(ZipNameMismatchBetweenLocalAndCentral) {
  CHECK(Fails({{.name = "a.js", .data = "x", .local_name = "b.js"}}));
  CHECK(Fails({{.name = "a.js", .data = "x", .local_name = "a.jsx"}}));
}

TEST(ZipEncryptedFails) { CHECK(Fails({{.name = "a", .data = "x", .flags = 1}})); }

TEST(ZipUnsupportedMethodFails) { CHECK(Fails({{.name = "a", .data = "x", .method = 12}})); }

TEST(ZipSaturatedFieldsFail) {
  CHECK(Fails({{.name = "a", .data = "x", .packed_size = 0xFFFFFFFF}}));
  CHECK(Fails({{.name = "a", .data = "x", .size = 0xFFFFFFFF}}));
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.count = 0xFFFF})).has_value());
}

TEST(ZipZip64MarkersAloneAreFine) {
  // A ZIP64 extra field (id 1, 8 bytes) and a ZIP64 end locator, with no field saturated.
  std::string extra;
  Put16(extra, 1);
  Put16(extra, 8);
  Put32(extra, 0);
  Put32(extra, 0);
  std::string locator;
  Put32(locator, 0x07064b50);
  Put32(locator, 0);
  Put32(locator, 0);
  Put32(locator, 0);
  CHECK(ReadZip(Zip({{.name = "a", .data = "x", .extra = extra}}, {.before_end = locator}))
            .has_value());
}

TEST(ZipTotalOverLimit) {
  const std::vector<Item> items = {{.name = "a", .data = "12345"}, {.name = "b", .data = "12345"}};
  CHECK(ReadZip(Zip(items), {.most_bytes = 10}).has_value());
  CHECK(!ReadZip(Zip(items), {.most_bytes = 9}).has_value());
}

TEST(ZipFileCountOverLimit) {
  const std::vector<Item> items = {{.name = "a"}, {.name = "d/"}, {.name = "b"}};
  CHECK(ReadZip(Zip(items), {.most_files = 3}).has_value());
  CHECK(!ReadZip(Zip(items), {.most_files = 2}).has_value());
}

TEST(ZipInflatedSizeDiffersFromDeclared) {
  CHECK(Fails({{.name = "a", .data = "hello", .method = 8, .size = 3}}));
  CHECK(Fails({{.name = "a", .data = "hello", .method = 8, .size = 9}}));
  CHECK(Fails({{.name = "a", .data = "", .method = 8, .packed = std::string("\x4B\x04\x00", 3)}}));
}

TEST(ZipStoredSizesMustAgree) { CHECK(Fails({{.name = "a", .data = "abc", .size = 2}})); }

TEST(ZipDeflateMustEndExactly) {
  // Not final, then bytes left after the end.
  CHECK(Fails({{.name = "a", .data = "abc", .method = 8, .packed = StoredBlock("abc", false)}}));
  CHECK(Fails({{.name = "a", .data = "", .method = 8, .packed = std::string("\x03\x00\x00", 3)}}));
  CHECK(Fails({{.name = "a", .data = "abc", .method = 8, .packed = std::string("\x01\x03", 2)}}));
}

TEST(ZipEndRecordMustReachTheEnd) {
  CHECK(!ReadZip(Zip({{.name = "a", .data = "x"}}, {.after = "junk"})).has_value());
  // A fake end record inside the comment is not the one that counts.
  const std::string fake = std::string("PK\x05\x06") + std::string(18, '\x01') + "end";
  const auto files = ReadZip(Zip({{.name = "a", .data = "x"}}, {.comment = fake}));
  CHECK(files && files->size() == 1 && (*files)[0].name == "a");
}

TEST(ZipCountMustMatchDirectory) {
  CHECK(!ReadZip(Zip({{.name = "a"}, {.name = "b"}}, {.count = 1})).has_value());
  CHECK(!ReadZip(Zip({{.name = "a"}}, {.count = 2})).has_value());
}

TEST(ZipUnsafeNamesFail) {
  for (const char* name :
       {"../a",   "a/../b",  "..",         ".",       "/a",    "C:/a",     "a:b",  "a\\b",
        "a//b",   "a/./b",   "CON",        "con.txt", "a/NUL", "nul .txt", "Com1", "lpt9.x",
        "CONIN$", "conout$", "aux.tar.gz", "prn",     "a./b",  "a /b",     "a.",   "a ",
        "a?b",    "a*b",     "a<b",        "a>b",     "a|b",   "a\"b",     ""}) {
    CHECK(NameFails(name));
  }
  CHECK(NameFails(std::string("a\x01")));
  CHECK(NameFails(std::string("a\0b", 3)));
  CHECK(NameFails("COM\xC2\xB9"));
  CHECK(NameFails("lpt\xC2\xB2.txt"));
  CHECK(NameFails("com\xC2\xB3 "));
  // Not UTF-8: a lone continuation byte, an overlong dot, a surrogate.
  CHECK(NameFails("a\x80"));
  CHECK(NameFails("a\xC0\xAE"));
  CHECK(NameFails("a\xED\xA0\x80"));
}

TEST(ZipFineNames) {
  for (const char* name :
       {"a", "a.js", "dir/sub/a.js", "console.js", "com10", "comma", "nul_x", "aux1", "a b",
        ".hidden", "..x", "x..y", "caf\xC3\xA9", "_locales/en/m.json"}) {
    CHECK(!NameFails(name));
  }
}

TEST(ZipDuplicateNamesFail) {
  CHECK(Fails({{.name = "A.js", .data = "1"}, {.name = "a.js", .data = "2"}}));
  CHECK(Fails({{.name = "a", .data = "1"}, {.name = "a", .data = "2"}}));
  CHECK(Fails({{.name = "D/"}, {.name = "d/"}}));
  CHECK(Fails({{.name = "d/"}, {.name = "d", .data = "x"}}));
}
