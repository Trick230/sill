// What the pages of every window share: the engine itself, and what it keeps for each store.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "core/site_zoom.h"
#include "engine/blocker.h"
#include "engine/engine_store.h"
#include "engine/environment.h"
#include "engine/extensions.h"
#include "engine/permissions.h"
#include "platform/ui_thread.h"

namespace sill {

class Environment;

// The pages of a window.
class EngineUser {
 public:
  // The engine profile of a store with a live page, or null when there is none.
  virtual StoreHandle StoreIn(const std::wstring& store) const = 0;
  virtual void OnScriptsChanged() = 0;
  virtual void OnEngineGone() = 0;  // with every page

 protected:
  ~EngineUser() = default;
};

class Engine {
 public:
  struct Config {
    std::wstring user_data_dir;
    std::wstring blocker_dir;
    std::wstring extensions_dir;
    std::function<void()> on_extensions;  // the list changed
    std::function<void()> on_gone;
    std::vector<std::wstring> filter_lists;
    // Of those, the ones whose script filters may do anything.
    std::vector<std::wstring> trusted_lists;
    std::wstring user_filters;  // a file of the user's own filters, read with the lists
    SiteZoom zoom;
    std::function<void(const SiteZoom&)> on_zoom;
  };

  Engine(UiThread& ui_thread, Config config);
  ~Engine();
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  // Each is taken out before it goes.
  void Add(EngineUser* user) { users_.push_back(user); }
  void Remove(EngineUser* user) { std::erase(users_, user); }
  StoreHandle StoreOf(const std::wstring& store) const;

  Environment& environment() { return *environment_; }
  Blocker& blocker() { return blocker_; }
  Extensions& extensions() { return extensions_; }
  SiteZoom& zoom() { return zoom_; }
  void OnGone();     // its process ended: every window is told, once
  void SaveZoom();   // soon
  void FlushZoom();  // what waits to be saved

  // What sites were allowed and refused, as far as it is known.
  using Permissions = std::map<std::wstring, std::vector<SitePermission>>;
  Permissions& permissions() { return permissions_; }
  // Of stores and hosts, that the user accepted until Sill closes.
  using Certificates = std::set<std::tuple<std::wstring, std::wstring, std::wstring>>;
  Certificates& certificates() { return certificates_; }

 private:
  UiThread& ui_thread_;
  std::vector<EngineUser*> users_;
  Permissions permissions_;
  Certificates certificates_;
  SiteZoom zoom_;
  bool zoom_saving_ = false;
  std::function<void(const SiteZoom&)> on_zoom_;
  std::function<void()> on_gone_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
  std::unique_ptr<Environment> environment_;
  Blocker blocker_;
  Extensions extensions_;
};

}  // namespace sill
