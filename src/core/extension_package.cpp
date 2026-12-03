#include "core/extension_package.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

#include "core/utf.h"

namespace sill {
namespace {

constexpr size_t kIdLength = 32;
constexpr size_t kMaxHeader = 1 << 20;

uint32_t Little(std::string_view data, size_t at) {
  uint32_t value = 0;
  for (size_t i = 0; i < 4; ++i) {
    value |= static_cast<uint32_t>(static_cast<unsigned char>(data[at + i])) << (8 * i);
  }
  return value;
}

std::optional<uint64_t> Varint(std::string_view& data) {
  uint64_t value = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (data.empty()) return std::nullopt;
    const auto byte = static_cast<unsigned char>(data.front());
    data.remove_prefix(1);
    value |= static_cast<uint64_t>(byte & 0x7F) << shift;
    if (byte < 0x80) return value;
  }
  return std::nullopt;
}

// The fields of a protocol buffer that hold bytes.
struct Field {
  uint64_t number = 0;
  std::string_view bytes;
};
std::optional<std::vector<Field>> Fields(std::string_view data) {
  std::vector<Field> fields;
  while (!data.empty()) {
    const auto tag = Varint(data);
    if (!tag) return std::nullopt;
    switch (*tag & 7) {
      case 0:
        if (!Varint(data)) return std::nullopt;
        break;
      case 1:
        if (data.size() < 8) return std::nullopt;
        data.remove_prefix(8);
        break;
      case 2: {
        const auto size = Varint(data);
        if (!size || *size > data.size()) return std::nullopt;
        fields.push_back({*tag >> 3, data.substr(0, static_cast<size_t>(*size))});
        data.remove_prefix(static_cast<size_t>(*size));
        break;
      }
      case 5:
        if (data.size() < 4) return std::nullopt;
        data.remove_prefix(4);
        break;
      default:
        return std::nullopt;
    }
  }
  return fields;
}

std::wstring Query(const StoreItem& item, const std::wstring& engine_version) {
  const std::wstring base = item.store == StoreItem::Store::kChrome
                                ? L"https://clients2.google.com/service/update2/crx"
                                : L"https://edge.microsoft.com/extensionwebstorebase/v1/crx";
  return base + L"?os=win&arch=x64&prod=chromiumcrx&prodchannel=&prodversion=" + engine_version +
         L"&lang=en-US&acceptformat=crx3";
}

// What "__MSG_name__" stands for.
std::string Resolved(const std::string& text, const Json& messages) {
  if (!text.starts_with("__MSG_") || !text.ends_with("__") || text.size() < 9) return text;
  std::string name = text.substr(6, text.size() - 8);
  const auto lower = [](std::string value) {
    std::ranges::transform(value, value.begin(), [](char c) {
      return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    });
    return value;
  };
  name = lower(name);
  for (const auto& [key, value] : messages.object) {
    if (lower(key) == name) return value["message"].string;
  }
  return text;
}

struct Ability {
  const char* permission;
  const wchar_t* text;
};
constexpr Ability kAbilities[] = {
    {"tabs", L"see the pages you open"},
    {"history", L"see and change your history"},
    {"bookmarks", L"see and change your bookmarks"},
    {"downloads", L"see and start downloads"},
    {"cookies", L"see and change the cookies of sites"},
    {"webRequest", L"see what pages ask for"},
    {"declarativeNetRequest", L"block what pages ask for"},
    {"declarativeNetRequestWithHostAccess", L"block what pages ask for"},
    {"nativeMessaging", L"talk to programs on this PC"},
    {"proxy", L"change how you are connected"},
    {"clipboardRead", L"see what you copied"},
    {"geolocation", L"know where you are"},
    {"notifications", L"show notifications"},
    {"management", L"manage other extensions"},
    {"debugger", L"control pages entirely"},
    {"privacy", L"change privacy settings"},
};

bool IsEverySite(std::string_view pattern) {
  return pattern == "<all_urls>" || pattern == "*://*/*" || pattern == "http://*/*" ||
         pattern == "https://*/*";
}

}  // namespace

bool IsExtensionId(std::string_view id) {
  return id.size() == kIdLength &&
         std::ranges::all_of(id, [](char c) { return c >= 'a' && c <= 'p'; });
}

std::wstring ExtensionIconKey(const std::string& id) {
  return L"https://" + FromUtf8(id) + L".extension/";
}

std::optional<StoreItem> StoreItemOf(std::wstring_view url) {
  struct Page {
    std::wstring_view prefix;
    StoreItem::Store store;
  };
  constexpr Page kPages[] = {
      {L"https://chromewebstore.google.com/detail/", StoreItem::Store::kChrome},
      {L"https://chrome.google.com/webstore/detail/", StoreItem::Store::kChrome},
      {L"https://microsoftedge.microsoft.com/addons/detail/", StoreItem::Store::kEdge},
  };
  for (const Page& page : kPages) {
    if (!url.starts_with(page.prefix)) continue;
    std::wstring_view rest = url.substr(page.prefix.size());
    rest = rest.substr(0, rest.find_first_of(L"?#"));
    // After a name, which is free and may look like an id, or alone.
    const size_t slash = rest.find(L'/');
    const std::string first = ToUtf8(rest.substr(0, slash));
    rest.remove_prefix(slash == std::wstring_view::npos ? rest.size() : slash + 1);
    const std::string second = ToUtf8(rest.substr(0, rest.find(L'/')));
    if (!second.empty()) {
      if (IsExtensionId(second)) return StoreItem{page.store, second};
    } else if (IsExtensionId(first)) {
      return StoreItem{page.store, first};
    }
  }
  return std::nullopt;
}

std::wstring PackageUrl(const StoreItem& item, const std::wstring& engine_version) {
  return Query(item, engine_version) + L"&response=redirect&x=id%3D" + FromUtf8(item.id) +
         L"%26installsource%3Dondemand%26uc";
}

std::wstring UpdateUrl(const StoreItem& item, const std::wstring& engine_version,
                       const std::string& version) {
  return Query(item, engine_version) + L"&response=updatecheck&x=id%3D" + FromUtf8(item.id) +
         L"%26v%3D" + FromUtf8(version) + L"%26uc";
}

std::string UpdateVersion(std::string_view xml) {
  const size_t check = xml.find("<updatecheck");
  if (check == std::string_view::npos) return {};
  xml = xml.substr(check, xml.find('>', check) - check);
  if (xml.find("status=\"ok\"") == std::string_view::npos) return {};
  constexpr std::string_view kVersion = " version=\"";
  const size_t found = xml.find(kVersion);
  if (found == std::string_view::npos) return {};
  xml.remove_prefix(found + kVersion.size());
  const std::string version(xml.substr(0, xml.find('"')));
  return version.find_first_not_of("0123456789.") == std::string::npos ? version : std::string();
}

std::optional<Package> ParsePackage(std::string_view data) {
  constexpr size_t kStart = 12;
  if (data.size() < kStart || !data.starts_with("Cr24") || Little(data, 4) != 3) {
    return std::nullopt;
  }
  const size_t size = Little(data, 8);
  if (size > kMaxHeader || size > data.size() - kStart) return std::nullopt;
  const auto header = Fields(data.substr(kStart, size));
  if (!header) return std::nullopt;
  Package package;
  package.zip = kStart + size;
  std::string_view inner;
  for (const Field& field : *header) {
    constexpr uint64_t kRsa = 2;
    constexpr uint64_t kSignedHeader = 10'000;
    if (field.number == kSignedHeader) inner = field.bytes;
    if (field.number != kRsa) continue;
    const auto proof = Fields(field.bytes);
    if (!proof) return std::nullopt;
    PackageProof out;
    for (const Field& part : *proof) {
      if (part.number == 1) out.key = part.bytes;
      if (part.number == 2) out.signature = part.bytes;
    }
    package.proofs.push_back(std::move(out));
  }
  const auto signed_fields = Fields(inner);
  if (!signed_fields) return std::nullopt;
  for (const Field& field : *signed_fields) {
    if (field.number == 1) package.id = field.bytes;
  }
  if (package.id.size() != 16 || package.proofs.empty()) return std::nullopt;
  package.signed_header = std::string("CRX3 SignedData\0", 16);
  for (int shift = 0; shift < 32; shift += 8) {
    package.signed_header += static_cast<char>((inner.size() >> shift) & 0xFF);
  }
  package.signed_header += inner;
  return package;
}

std::string ExtensionIdOf(std::string_view hash) {
  std::string id;
  for (size_t i = 0; i < 16 && i < hash.size(); ++i) {
    const auto byte = static_cast<unsigned char>(hash[i]);
    id += static_cast<char>('a' + (byte >> 4));
    id += static_cast<char>('a' + (byte & 15));
  }
  return id;
}

std::string ManifestWithKey(std::string_view manifest, std::string_view key_base64) {
  const auto json = Json::Parse(manifest);
  if (!json || json->type != Json::Type::kObject) return {};
  std::string out(manifest);
  if (json->Has("key")) {
    // Another one would give it another id. The last of two with a name is the one that counts.
    const size_t end = out.rfind('}');
    if (end == std::string::npos) return {};
    size_t last = out.find_last_not_of(" \t\r\n", end - 1);
    const bool comma = last != std::string::npos && out[last] != ',' && out[last] != '{';
    out.insert(end, (comma ? ",\"key\":\"" : "\"key\":\"") + std::string(key_base64) + "\"");
    return out;
  }
  const size_t start = out.find('{');
  out.insert(start + 1,
             "\"key\":\"" + std::string(key_base64) + "\"" + (json->object.empty() ? "" : ","));
  return out;
}

std::optional<ExtensionCommand> ParseExtensionKeys(std::string_view text) {
  ExtensionCommand out;
  out.text = text;
  std::string_view key;
  for (size_t from = 0; from <= text.size();) {
    const size_t end = std::min(text.find('+', from), text.size());
    const std::string_view part = text.substr(from, end - from);
    from = end + 1;
    if (part == "Ctrl") {
      out.control = true;
    } else if (part == "Alt") {
      out.alt = true;
    } else if (part == "Shift") {
      out.shift = true;
    } else if (key.empty()) {
      key = part;
    } else {
      return std::nullopt;
    }
  }
  // Both together are the key that writes other characters.
  if (key.empty() || out.control == out.alt) return std::nullopt;
  if (key.size() == 1) {
    if ((key[0] < 'A' || key[0] > 'Z') && (key[0] < '0' || key[0] > '9')) return std::nullopt;
    out.key = static_cast<unsigned char>(key[0]);
    // What every field and page understands.
    const std::string_view kept = out.shift ? "RVZ" : "ACPRSVXYZ";
    if (out.control && kept.contains(key[0])) return std::nullopt;
    return out;
  }
  struct Named {
    const char* name;
    uint32_t key;
  };
  constexpr Named kNamed[] = {
      {"Space", 0x20},  {"PageUp", 0x21}, {"PageDown", 0x22}, {"End", 0x23},  {"Home", 0x24},
      {"Left", 0x25},   {"Up", 0x26},     {"Right", 0x27},    {"Down", 0x28}, {"Insert", 0x2D},
      {"Delete", 0x2E}, {"Comma", 0xBC},  {"Period", 0xBE}};
  for (const Named& named : kNamed) {
    if (key == named.name) {
      out.key = named.key;
      const bool arrow = out.key >= 0x25 && out.key <= 0x28;
      const bool edits = out.key == 0x23 || out.key == 0x24 || out.key == 0x2D || out.key == 0x2E;
      if (out.control && (arrow || edits)) return std::nullopt;                  // in text
      if (out.alt && !out.shift && arrow && (out.key & 1)) return std::nullopt;  // back, forward
      return out;
    }
  }
  return std::nullopt;
}

std::optional<ExtensionManifest> ReadManifest(std::string_view manifest, const Json& messages) {
  const auto json = Json::Parse(manifest);
  if (!json || json->type != Json::Type::kObject) return std::nullopt;
  const Json& m = *json;
  ExtensionManifest out;
  out.name = FromUtf8(Resolved(m["name"].string, messages));
  out.description = FromUtf8(Resolved(m["description"].string, messages));
  out.version = m["version"].string;
  out.manifest_version = static_cast<int>(m["manifest_version"].number);
  out.default_locale = m["default_locale"].string;
  const Json& action = m.Has("action")           ? m["action"]
                       : m.Has("browser_action") ? m["browser_action"]
                                                 : m["page_action"];
  out.popup = action["default_popup"].string;
  out.options = m["options_ui"]["page"].string;
  if (out.options.empty()) out.options = m["options_page"].string;
  out.side_panel = m["side_panel"]["default_path"].string;
  out.worker = !m["background"]["service_worker"].string.empty();
  for (const auto& [name, command] : m["commands"].object) {
    const Json& keys = command["suggested_key"];
    const std::string& text = keys.type == Json::Type::kString ? keys.string
                              : keys.Has("windows")            ? keys["windows"].string
                                                               : keys["default"].string;
    if (auto found = ParseExtensionKeys(text)) {
      found->name = name;
      out.commands.push_back(std::move(*found));
    }
  }
  int best = 0;
  for (const Json* icons : {&action["default_icon"], &m["icons"]}) {
    if (icons->type == Json::Type::kString && out.icon.empty()) out.icon = icons->string;
    for (const auto& [size, path] : icons->object) {
      constexpr int kWanted = 32;
      const int value = std::atoi(size.c_str());
      const auto far = [](int side) { return std::abs(side - kWanted) + (side < kWanted ? 8 : 0); };
      if (best == 0 || far(value) < far(best)) {
        best = value;
        out.icon = path.string;
      }
    }
  }
  std::set<std::wstring> told;
  const auto tell = [&](const std::wstring& text) {
    if (told.insert(text).second) out.abilities.push_back(text);
  };
  bool every = false;
  std::set<std::string> sites;
  const auto hosts = [&](const Json& list) {
    for (const Json& pattern : list.array) {
      if (pattern.type == Json::Type::kString) out.rights.insert(pattern.string);
      if (IsEverySite(pattern.string)) {
        every = true;
      } else if (pattern.string.find("://") != std::string::npos) {
        const size_t from = pattern.string.find("://") + 3;
        sites.insert(pattern.string.substr(from, pattern.string.find('/', from) - from));
      }
    }
  };
  hosts(m["host_permissions"]);
  hosts(m["permissions"]);
  for (const Json& script : m["content_scripts"].array) hosts(script["matches"]);
  if (every) {
    tell(L"read and change what is on every site");
  } else if (!sites.empty()) {
    std::wstring text = L"read and change what is on ";
    size_t count = 0;
    for (const std::string& site : sites) {
      if (count == 3) break;
      text += (count++ == 0 ? L"" : L", ") + FromUtf8(site);
    }
    if (sites.size() > count) text += L" and others";
    tell(text);
  }
  for (const Json& permission : m["permissions"].array) {
    for (const Ability& ability : kAbilities) {
      if (permission.string == ability.permission) tell(ability.text);
    }
  }
  return out;
}

}  // namespace sill
