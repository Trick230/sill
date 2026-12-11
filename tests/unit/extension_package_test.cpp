#include "core/extension_package.h"

#include <cstdint>

#include "test.h"

using namespace sill;

namespace {

std::string Field(uint64_t number, const std::string& bytes) {
  std::string out;
  const auto varint = [&out](uint64_t value) {
    while (value >= 0x80) {
      out += static_cast<char>(value | 0x80);
      value >>= 7;
    }
    out += static_cast<char>(value);
  };
  varint(number << 3 | 2);
  varint(bytes.size());
  return out + bytes;
}

}  // namespace

TEST(StorePagesAreKnown) {
  const std::string id = "cjpalhdlnbpafiamejdnhcphjbkeiagm";
  const auto chrome = StoreItemOf(
      L"https://chromewebstore.google.com/detail/ublock/cjpalhdlnbpafiamejdnhcphjbkeiagm?hl=en");
  CHECK(chrome && chrome->id == id && chrome->store == StoreItem::Store::kChrome);
  const auto edge = StoreItemOf(
      L"https://microsoftedge.microsoft.com/addons/detail/x/cjpalhdlnbpafiamejdnhcphjbkeiagm");
  CHECK(edge && edge->store == StoreItem::Store::kEdge);
  CHECK(!StoreItemOf(L"https://chromewebstore.google.com/category/extensions"));
  const auto named = StoreItemOf(
      L"https://chromewebstore.google.com/detail/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"
      L"cjpalhdlnbpafiamejdnhcphjbkeiagm");
  CHECK(named && named->id == id);
  const auto alone =
      StoreItemOf(L"https://chromewebstore.google.com/detail/cjpalhdlnbpafiamejdnhcphjbkeiagm/");
  CHECK(alone && alone->id == id);
  CHECK(!StoreItemOf(L"https://evil.test/detail/x/cjpalhdlnbpafiamejdnhcphjbkeiagm"));
  CHECK(!IsExtensionId("cjpalhdlnbpafiamejdnhcphjbkeiagz"));
}

TEST(PackagesAreRead) {
  const std::string inner = Field(1, std::string(16, '\x12'));
  const std::string header =
      Field(2, Field(1, "key") + Field(2, "signature")) + Field(10000, inner);
  std::string data = "Cr24";
  data += std::string("\x03\0\0\0", 4);
  data += static_cast<char>(header.size());
  data += std::string(3, '\0');
  data += header + "PKzip";
  const auto package = ParsePackage(data);
  CHECK(package.has_value());
  CHECK(package->proofs.size() == 1 && package->proofs[0].key == "key");
  CHECK(package->proofs[0].signature == "signature");
  CHECK(data.substr(package->zip) == "PKzip");
  CHECK(ExtensionIdOf(package->id) == "bcbcbcbcbcbcbcbcbcbcbcbcbcbcbcbc");
  CHECK(package->signed_header.starts_with(std::string("CRX3 SignedData\0", 16)));
  CHECK(!ParsePackage(data.substr(0, 20)));
  CHECK(!ParsePackage("Cr24"));
  CHECK(!ParsePackage("PK"));
}

TEST(ManifestsGetTheirKey) {
  CHECK(ManifestWithKey("{}", "abc") == "{\"key\":\"abc\"}");
  CHECK(ManifestWithKey("{\"a\":1}", "abc") == "{\"key\":\"abc\",\"a\":1}");
  const auto again = Json::Parse(ManifestWithKey("{\"key\":\"old\",\"a\":1}", "abc"));
  CHECK(again && (*again)["key"].string == "abc");
  CHECK(ManifestWithKey("nothing", "abc").empty());
}

TEST(ManifestsSayWhatTheyCanDo) {
  const auto messages = Json::Parse("{\"AppName\":{\"message\":\"Nice\"}}");
  const auto manifest = ReadManifest(
      "{\"manifest_version\":3,\"name\":\"__MSG_appName__\",\"version\":\"1.2\",\"action\":{"
      "\"default_popup\":\"p.html\",\"default_icon\":{\"16\":\"a.png\",\"32\":\"b.png\"}},"
      "\"permissions\":[\"tabs\",\"storage\"],\"host_permissions\":[\"<all_urls>\"]}",
      *messages);
  CHECK(manifest.has_value());
  CHECK(manifest->name == L"Nice");
  CHECK(manifest->popup == "p.html");
  CHECK(manifest->icon == "b.png");
  CHECK(manifest->abilities.size() == 2);
  CHECK(manifest->rights.size() == 3);
  CHECK(!ReadManifest("[]", {}));
}

TEST(UpdatesAreRead) {
  CHECK(UpdateVersion(
            "<gupdate><app><updatecheck codebase=\"x\" status=\"ok\" version=\"2.0\"/>") == "2.0");
  CHECK(UpdateVersion("<app><updatecheck status=\"noupdate\" version=\"2.0\"/>").empty());
  CHECK(UpdateVersion("").empty());
}

TEST(ManifestsNameTheirKeys) {
  const auto manifest = ReadManifest(
      R"({"name":"N","version":"1","manifest_version":3,"background":{"service_worker":"w.js"},
          "commands":{"_execute_action":{"suggested_key":{"default":"Alt+Shift+Up"}},
                      "go":{"suggested_key":{"default":"Ctrl+Q","windows":"Ctrl+Shift+Y"}},
                      "none":{"description":"no key"}}})",
      {});
  CHECK(manifest && manifest->worker && manifest->commands.size() == 2);
  CHECK(manifest->commands[0].name == kActionCommand && manifest->commands[0].key == 0x26 &&
        manifest->commands[0].alt && manifest->commands[0].shift && !manifest->commands[0].control);
  CHECK(manifest->commands[1].name == "go" && manifest->commands[1].key == 'Y' &&
        manifest->commands[1].control && manifest->commands[1].shift);
  for (const char* refused :
       {"", "Y", "Shift+Y", "Ctrl+Alt+Y", "Ctrl+", "Ctrl+A+B", "Ctrl+C", "Ctrl+P", "Ctrl+Left",
        "Ctrl+Shift+Z", "Alt+Left", "Ctrl+Nothing", "MediaPlayPause"}) {
    CHECK(!ParseExtensionKeys(refused));
  }
  CHECK(ParseExtensionKeys("Ctrl+Shift+C") && ParseExtensionKeys("Alt+Comma") &&
        ParseExtensionKeys("Alt+Up"));
}

TEST(ManifestsNameTheirSidePanel) {
  const auto manifest = ReadManifest(
      R"({"name":"N","version":"1","manifest_version":3,"side_panel":{"default_path":"side.html"}})",
      {});
  CHECK(manifest && manifest->side_panel == "side.html" && manifest->popup.empty());
}
