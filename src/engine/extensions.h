// Extensions of the stores, kept for each store of sign-ins. Their packages are checked and
// unpacked here; the engine runs them.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/extension_package.h"
#include "engine/com.h"
#include "engine/engine_store.h"
#include "platform/ui_thread.h"

namespace sill {

struct ExtensionInfo {
  StoreItem item;
  std::string version;
  bool enabled = true;
  std::wstring folder;
  ExtensionManifest manifest;
};

class Extensions {
 public:
  struct Config {
    std::wstring dir;
    // The engine profile of a store with a live page, or null when there is none.
    std::function<StoreHandle(const std::wstring& store)> store_of;
    std::function<void()> on_changed;
  };
  // `error` is empty when it went well.
  using Done = std::function<void(std::wstring error)>;

  Extensions(UiThread& ui_thread, Config config);
  Extensions(const Extensions&) = delete;
  Extensions& operator=(const Extensions&) = delete;

  const std::vector<ExtensionInfo>& Of(const std::wstring& store);
  bool IsInstalled(const std::wstring& store, const std::string& id);

  // Brings the package. `ask` gets what it is and answers whether to go on.
  void Fetch(const StoreItem& item,
             std::function<void(std::optional<ExtensionInfo> info, std::wstring error)> done);
  // One that was fetched. Needs a live page.
  void Install(const std::wstring& store, ExtensionInfo info, Done done);
  void Remove(const std::wstring& store, const std::string& id, Done done);
  void SetEnabled(const std::wstring& store, const std::string& id, bool enabled, Done done);
  // Newer versions, once a day. They are installed when the store has a live page.
  void Update(const std::wstring& store);
  // A store that is gone, with the files that no other one uses.
  void Forget(const std::wstring& store);

 private:
  using Found = std::function<void(ICoreWebView2BrowserExtension* extension)>;

  void Load(const std::wstring& store);
  void Save(const std::wstring& store);
  std::wstring ListPath(const std::wstring& store) const;
  ComPtr<ICoreWebView2Profile7> ProfileOf(const std::wstring& store) const;
  void Find(const std::wstring& store, const std::string& id, Found found);
  void RemoveUnused();

  UiThread& ui_thread_;
  Config config_;
  std::map<std::wstring, std::vector<ExtensionInfo>> lists_;
  std::map<std::wstring, bool> updated_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
