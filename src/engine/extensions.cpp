#include "engine/extensions.h"

#include <algorithm>
#include <atomic>
#include <set>
#include <thread>
#include <utility>

#include "core/base64.h"
#include "core/download_list.h"
#include "core/path.h"
#include "core/update.h"
#include "core/utf.h"
#include "engine/webview2/engine_store.h"
#include "platform/crypto.h"
#include "platform/file.h"
#include "platform/http.h"
#include "platform/shell.h"

namespace sill {
namespace {

constexpr size_t kMaxPackage = 200u << 20;
constexpr size_t kMaxAnswer = 1u << 20;
constexpr wchar_t kRefused[] = L"refused.txt";  // the version that asks for more
constexpr uint64_t kUpdateMs = 24ull * 60 * 60 * 1'000;

std::wstring EngineVersion() {
  CoString version;
  if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, version.Out()))) return {};
  const std::wstring text = version.c_str();
  return text.substr(0, text.find(L' '));
}

Json Messages(const std::wstring& folder, const std::string& locale) {
  if (locale.empty() || locale.find_first_of("/\\:") != std::string::npos || locale == "..") {
    return {};
  }
  for (const std::string& name : {std::string("en"), std::string("en_US"), locale}) {
    const auto data = ReadWholeFile(
        JoinPath(JoinPath(JoinPath(folder, L"_locales"), FromUtf8(name)), L"messages.json"));
    const auto json = data ? Json::Parse(*data) : std::nullopt;
    if (json) return *json;
  }
  return {};
}

std::optional<ExtensionInfo> Read(const StoreItem& item, const std::wstring& folder) {
  const auto data = ReadWholeFile(JoinPath(folder, L"manifest.json"));
  auto plain = data ? ReadManifest(*data, {}) : std::nullopt;
  if (!plain) return std::nullopt;
  auto manifest = ReadManifest(*data, Messages(folder, plain->default_locale));
  if (!manifest) return std::nullopt;
  ExtensionInfo info;
  info.item = item;
  info.version = manifest->version;
  info.folder = folder;
  info.manifest = std::move(*manifest);
  return info;
}

struct Fetched {
  std::optional<ExtensionInfo> info;
  std::wstring error;
};

// Worker thread.
Fetched FetchPackage(const StoreItem& item, const std::wstring& dir) {
  const auto data = Download(PackageUrl(item, EngineVersion()), kMaxPackage);
  if (!data) return {std::nullopt, L"The store did not give the extension."};
  const auto package = ParsePackage(*data);
  if (!package) return {std::nullopt, L"What the store gave is not an extension."};
  const std::string_view zip = std::string_view(*data).substr(package->zip);
  // Signed with the key that its id comes from, or it is not the one that was asked for.
  const PackageProof* own = nullptr;
  for (const PackageProof& proof : package->proofs) {
    if (ExtensionIdOf(Sha256(proof.key)) == item.id) own = &proof;
  }
  if (!own || ExtensionIdOf(package->id) != item.id ||
      !IsSigned(own->key, own->signature, package->signed_header, zip)) {
    return {std::nullopt, L"The extension is not signed as it should be."};
  }
  const std::wstring base = JoinPath(dir, FromUtf8(item.id));
  static std::atomic<int> next = 0;  // so that two at once do not share it
  const std::wstring folder =
      JoinPath(base, std::to_wstring(UnixNow()) + std::to_wstring(1'000 + next++ % 1'000));
  const std::wstring file = folder + L".zip";
  if (!EnsureDirectory(dir) || !EnsureDirectory(base) || !EnsureDirectory(folder) ||
      !WriteFileAtomic(file, zip)) {
    return {std::nullopt, L"The extension could not be written."};
  }
  const bool unpacked = Unzip(file, folder);
  EraseFile(file);
  // The engine refuses names of its own, which the store adds.
  EraseFolder(JoinPath(folder, L"_metadata"));
  const auto manifest = unpacked ? ReadWholeFile(JoinPath(folder, L"manifest.json")) : std::nullopt;
  const std::string keyed =
      manifest ? ManifestWithKey(*manifest, ToBase64(own->key)) : std::string();
  if (keyed.empty() || !WriteFileAtomic(JoinPath(folder, L"manifest.json"), keyed)) {
    EraseFolder(folder);
    return {std::nullopt, L"The extension could not be unpacked."};
  }
  EraseFile(JoinPath(folder, L"manifest.json.bak"));
  auto info = Read(item, folder);
  if (!info || info->manifest.manifest_version != 3) {
    EraseFolder(folder);
    return {std::nullopt, info ? L"This extension is too old for the engine."
                               : L"The extension could not be understood."};
  }
  return {std::move(info), {}};
}

using StoreOf = std::function<StoreHandle(const std::wstring& store)>;
using Found = std::function<void(ICoreWebView2BrowserExtension* extension)>;

ComPtr<ICoreWebView2Profile7> ProfileOf(const StoreOf& store_of, const std::wstring& store) {
  const StoreHandle handle = store_of(store);
  if (!handle) return {};
  return SILL_AS(handle->profile, ICoreWebView2Profile7);
}

void FindExtension(const StoreOf& store_of, const std::weak_ptr<int>& alive,
                   const std::wstring& store, const std::string& id, Found found) {
  const auto profile = ProfileOf(store_of, store);
  if (!profile) {
    found(nullptr);
    return;
  }
  const HRESULT result = profile->GetBrowserExtensions(
      SILL_CALLBACK(ProfileGetBrowserExtensionsCompletedHandler,
                    [alive, id, found](HRESULT status, ICoreWebView2BrowserExtensionList* list) {
                      if (alive.expired()) return;
                      UINT count = 0;
                      if (SUCCEEDED(status) && list) list->get_Count(&count);
                      for (UINT i = 0; i < count; ++i) {
                        ComPtr<ICoreWebView2BrowserExtension> extension;
                        CoString own;
                        if (SUCCEEDED(list->GetValueAtIndex(i, extension.Out())) &&
                            SUCCEEDED(extension->get_Id(own.Out())) && ToUtf8(own.c_str()) == id) {
                          found(extension.get());
                          return;
                        }
                      }
                      found(nullptr);
                    })
          .get());
  if (FAILED(result)) found(nullptr);
}

}  // namespace

Extensions::Extensions(UiThread& ui_thread, Config config)
    : ui_thread_(ui_thread), config_(std::move(config)) {}

std::wstring Extensions::ListPath(const std::wstring& store) const {
  return JoinPath(config_.dir,
                  std::wstring(L"list") + (store.empty() ? L"" : L"-") + store + L".txt");
}

void Extensions::Load(const std::wstring& store) {
  if (lists_.contains(store)) return;
  std::vector<ExtensionInfo>& list = lists_[store];
  // Store, id, whether it is on, and its folder.
  std::string_view rest;
  const std::string data = ReadWholeFile(ListPath(store)).value_or("");
  rest = data;
  while (!rest.empty()) {
    const size_t end = rest.find('\n');
    std::string_view line = rest.substr(0, end);
    rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    std::vector<std::string> parts;
    while (true) {
      const size_t tab = line.find('\t');
      parts.emplace_back(line.substr(0, tab));
      if (tab == std::string_view::npos) break;
      line.remove_prefix(tab + 1);
    }
    if (parts.size() != 4 || !IsExtensionId(parts[1]) ||
        parts[3].find_first_not_of("0123456789") != std::string::npos) {
      continue;
    }
    const StoreItem item{parts[0] == "edge" ? StoreItem::Store::kEdge : StoreItem::Store::kChrome,
                         parts[1]};
    const std::wstring version_folder =
        JoinPath(JoinPath(config_.dir, FromUtf8(item.id)), FromUtf8(parts[3]));
    auto info = Read(item, version_folder);
    if (!info) {
      // It may be read another time: it stays in the list.
      info.emplace();
      info->item = item;
      info->folder = version_folder;
      info->manifest.name = FromUtf8(item.id);
    }
    info->enabled = parts[2] == "1";
    list.push_back(std::move(*info));
  }
}

void Extensions::Save(const std::wstring& store) {
  std::string out;
  for (const ExtensionInfo& info : lists_[store]) {
    out += std::string(info.item.store == StoreItem::Store::kEdge ? "edge" : "chrome") + '\t' +
           info.item.id + '\t' + (info.enabled ? '1' : '0') + '\t' + ToUtf8(FileName(info.folder)) +
           '\n';
  }
  EnsureDirectory(config_.dir);
  if (WriteFileAtomic(ListPath(store), out)) RemoveUnused();
}

const std::vector<ExtensionInfo>& Extensions::Of(const std::wstring& store) {
  Load(store);
  return lists_[store];
}

bool Extensions::IsInstalled(const std::wstring& store, const std::string& id) {
  return std::ranges::any_of(Of(store),
                             [&id](const ExtensionInfo& info) { return info.item.id == id; });
}

void Extensions::Fetch(const StoreItem& item,
                       std::function<void(std::optional<ExtensionInfo>, std::wstring)> done) {
  std::thread([alive = std::weak_ptr<int>(alive_), post = ui_thread_.Poster(), item,
               dir = config_.dir, done = std::move(done)] {
    Fetched fetched = FetchPackage(item, dir);
    post([alive, done, fetched = std::move(fetched)] {
      if (!alive.expired()) done(fetched.info, fetched.error);
    });
  }).detach();
}

void Extensions::Install(const std::wstring& store, ExtensionInfo info, Done done) {
  const auto profile = ProfileOf(config_.store_of, store);
  if (!profile) {
    done(L"Open a page first.");
    return;
  }
  const std::wstring folder = info.folder;
  const HRESULT result = profile->AddBrowserExtension(
      folder.c_str(),
      SILL_CALLBACK(ProfileAddBrowserExtensionCompletedHandler,
                    [this, alive = std::weak_ptr<int>(alive_), store, info = std::move(info), done](
                        HRESULT status, ICoreWebView2BrowserExtension* extension) {
                      if (alive.expired()) return;
                      CoString id;
                      if (FAILED(status) || !extension || FAILED(extension->get_Id(id.Out())) ||
                          ToUtf8(id.c_str()) != info.item.id) {
                        // Not left to run where nothing lists it.
                        if (SUCCEEDED(status) && extension) extension->Remove(nullptr);
                        done(L"The engine did not accept the extension.");
                        return;
                      }
                      Load(store);
                      std::vector<ExtensionInfo>& list = lists_[store];
                      const auto same = std::ranges::find_if(list, [&info](const ExtensionInfo& e) {
                        return e.item.id == info.item.id;
                      });
                      if (same == list.end()) {
                        list.push_back(info);
                      } else {
                        *same = info;
                      }
                      Save(store);
                      done({});
                      config_.on_changed();
                    })
          .get());
  if (FAILED(result)) done(L"The engine did not accept the extension.");
}

void Extensions::Remove(const std::wstring& store, const std::string& id, Done done) {
  if (!ProfileOf(config_.store_of, store)) {
    done(L"Open a page first.");
    return;
  }
  FindExtension(
      config_.store_of, alive_, store, id,
      [this, store, id, done](ICoreWebView2BrowserExtension* extension) {
        const auto forget = [this, alive = std::weak_ptr<int>(alive_), store, id, done] {
          if (alive.expired()) return;
          Load(store);
          std::erase_if(lists_[store],
                        [&id](const ExtensionInfo& info) { return info.item.id == id; });
          Save(store);
          done({});
          config_.on_changed();
        };
        if (!extension) {
          forget();
          return;
        }
        extension->Remove(
            SILL_CALLBACK(BrowserExtensionRemoveCompletedHandler, [forget, done](HRESULT status) {
              if (SUCCEEDED(status)) {
                forget();
              } else {
                done(L"The engine did not remove the extension.");
              }
            }).get());
      });
}

void Extensions::SetEnabled(const std::wstring& store, const std::string& id, bool enabled,
                            Done done) {
  FindExtension(config_.store_of, alive_, store, id,
                [this, store, id, enabled, done](ICoreWebView2BrowserExtension* extension) {
                  if (!extension) {
                    done(ProfileOf(config_.store_of, store)
                             ? L"The engine does not have the extension."
                             : L"Open a page first.");
                    return;
                  }
                  extension->Enable(
                      enabled, SILL_CALLBACK(BrowserExtensionEnableCompletedHandler,
                                             [this, alive = std::weak_ptr<int>(alive_), store, id,
                                              enabled, done](HRESULT status) {
                                               if (alive.expired()) return;
                                               if (FAILED(status)) {
                                                 done(L"The engine did not change the extension.");
                                                 return;
                                               }
                                               Load(store);
                                               for (ExtensionInfo& info : lists_[store]) {
                                                 if (info.item.id == id) info.enabled = enabled;
                                               }
                                               Save(store);
                                               done({});
                                               config_.on_changed();
                                             })
                                   .get());
                });
}

void Extensions::Update(const std::wstring& store) {
  if (std::exchange(updated_[store], true) || Of(store).empty()) return;
  // Its age is that of the last time.
  const std::wstring mark = ListPath(store) + L".checked";
  const auto age = FileAgeMs(mark);
  if (age && *age < kUpdateMs) return;
  RemoveUnused();
  WriteFileAtomic(mark, "checked");
  EraseFile(mark + L".bak");
  std::thread([this, alive = std::weak_ptr<int>(alive_), post = ui_thread_.Poster(), store,
               list = Of(store), dir = config_.dir] {
    for (const ExtensionInfo& info : list) {
      const auto answer = Download(UpdateUrl(info.item, EngineVersion(), info.version), kMaxAnswer);
      const std::string version = answer ? UpdateVersion(*answer) : std::string();
      const std::wstring refused = JoinPath(JoinPath(dir, FromUtf8(info.item.id)), kRefused);
      if (version.empty() || !IsNewerVersion(version, info.version) ||
          ReadWholeFile(refused) == version) {
        continue;
      }
      Fetched fetched = FetchPackage(info.item, dir);
      if (!fetched.info) continue;
      // What it may do has to be agreed to first.
      if (!std::ranges::includes(info.manifest.rights, fetched.info->manifest.rights)) {
        EraseFolder(fetched.info->folder);
        WriteCacheFile(refused, version);
        continue;
      }
      post([this, alive, store, next = *fetched.info] {
        if (alive.expired() || !IsInstalled(store, next.item.id)) return;
        ExtensionInfo info_next = next;
        for (const ExtensionInfo& now : lists_[store]) {
          if (now.item.id == next.item.id) info_next.enabled = now.enabled;
        }
        Install(store, info_next, [this, alive, store, info_next](const std::wstring& error) {
          if (!alive.expired() && error.empty() && !info_next.enabled) {
            SetEnabled(store, info_next.item.id, false, [](const std::wstring&) {});
          }
        });
      });
    }
  }).detach();
}

void Extensions::Forget(const std::wstring& store) {
  lists_.erase(store);
  EraseFile(ListPath(store));
  RemoveUnused();
}

void Extensions::RemoveUnused() {
  // Lists of stores that were not opened count too.
  std::set<std::wstring> used;
  for (const std::wstring& name : FilesIn(config_.dir, L"list*.txt")) {
    const auto data = ReadWholeFile(JoinPath(config_.dir, name));
    if (!data) return;  // nothing may be taken for unused
    std::string_view rest = *data;
    while (!rest.empty()) {
      const size_t end = rest.find('\n');
      const std::string_view line = rest.substr(0, end);
      rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
      const size_t first = line.find('\t');
      const size_t last = line.rfind('\t');
      if (first == std::string_view::npos || last < first + 33) continue;
      used.insert(JoinPath(FromUtf8(line.substr(first + 1, 32)), FromUtf8(line.substr(last + 1))));
    }
  }
  for (const std::wstring& id : FoldersIn(config_.dir)) {
    if (!IsExtensionId(ToUtf8(id))) continue;
    size_t left = 0;
    const std::wstring id_folder = JoinPath(config_.dir, id);
    for (const std::wstring& version : FoldersIn(id_folder)) {
      // One that was just fetched may wait for an answer.
      constexpr int64_t kGraceSeconds = 3'600;
      const int64_t made = std::wcstoll(version.substr(0, 10).c_str(), nullptr, 10);
      const bool fresh = UnixNow() - made < kGraceSeconds;
      if (used.contains(JoinPath(id, version)) || fresh) {
        ++left;
      } else {
        EraseFolder(JoinPath(id_folder, version));
      }
    }
    if (left == 0) {
      for (const std::wstring& file : FilesIn(id_folder, L"*")) {
        DeleteOneFile(JoinPath(id_folder, file));
      }
    }
    if (left == 0) RemoveEmptyFolder(id_folder);
  }
}

}  // namespace sill
