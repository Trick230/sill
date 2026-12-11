// Content blocking. The engine does the matching: Sill only writes the rules of a small extension,
// so no request passes through Sill and no extension process runs. The sheet that hides elements on
// every page is also part of it.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "engine/com.h"
#include "engine/engine_store.h"
#include "platform/ui_thread.h"

namespace sill {

class Blocker {
 public:
  struct Config {
    std::wstring dir;                 // rules, rebuilt when missing
    std::wstring marker_path;         // inside the engine profile, so both are lost together
    std::vector<std::wstring> lists;  // addresses of filter lists; none turns blocking off
    // Lists that may use the script filters that can do anything, like the lists of uBlock Origin
    // itself. Those are always trusted.
    std::vector<std::wstring> trusted;
    std::wstring user_filters;  // a file of the user's own, never trusted; empty for none
  };
  // The engine profile of a store with a live page, or null when there is none.
  using StoreProvider = std::function<StoreHandle(const std::wstring& store)>;

  Blocker(UiThread& ui_thread, Config config, StoreProvider store_of);
  Blocker(const Blocker&) = delete;
  Blocker& operator=(const Blocker&) = delete;

  bool enabled() const { return !config_.lists.empty(); }
  bool rules_installed() const;

  // The engine's own tracking prevention, for every site.
  void SetStrict(bool strict);
  // The scripts of pages may be others by now.
  void SetOnScripts(std::function<void()> on_scripts) { on_scripts_ = std::move(on_scripts); }
  // Other lists, read at once. Blocking is not turned on or off here.
  void SetLists(std::vector<std::wstring> lists);
  // Reads the user's own filters again when the file changed.
  void CheckUserFilters();

  // The engine runs: installs rules it does not have yet, and refreshes old lists.
  void OnViewCreated(const std::wstring& store);
  void OnEngineGone();
  void Forget(const std::wstring& store);  // it is gone

  bool IsSiteAllowed(std::wstring_view host) const;
  const std::set<std::string, std::less<>>& allowed_sites() const { return allowed_sites_; }

  // The lists keep this page from opening windows there.
  bool IsPopupBlocked(std::wstring_view opener_host, std::wstring_view host) const;

  // Where a page that only leads to another one goes to, or empty.
  std::wstring SkipTarget(const std::wstring& url) const;

  // A script to run before those of a page of this host, or empty.
  std::wstring PageScript(std::wstring_view host) const;

  // A script that hides what the lists name on this host, or empty. For pages that start to load.
  std::wstring HideScript(std::wstring_view host) const;

  // Turns blocking off, or on again, for a site. `done` runs once the engine uses the new rules.
  void ToggleSite(std::wstring_view host, std::function<void()> done);

 private:
  // The allowed entry that covers the host, which may be a parent domain.
  std::set<std::string, std::less<>>::const_iterator FindAllowed(std::string_view host) const;
  void ForgetScript();
  bool ListsAreOld() const;
  std::string UserFilters() const;  // the text of the file, or nothing
  std::vector<bool> Trust() const;  // of each list, whether its script filters may do anything
  struct Store {
    std::string installed;  // generation the engine has
    bool installing = false;
    bool is_protected = false;  // the engine's own tracking prevention is set
  };
  Store& Of(const std::wstring& store);
  std::wstring MarkerPath(const std::wstring& store) const;
  void Protect(const std::wstring& store);
  void StartUpdate();
  void Install(const std::wstring& store);
  void FinishInstall(const std::wstring& store, const std::string& generation, bool ok);
  std::string Manifest() const;
  std::string Generation() const;  // of the rules on disk, empty when there are none

  UiThread& ui_thread_;
  Config config_;
  StoreProvider store_of_;
  std::wstring extension_dir_;
  std::set<std::string, std::less<>> allowed_sites_;
  std::vector<std::function<void()>> waiting_;
  std::map<std::wstring, Store> stores_;
  uint64_t last_attempt_ms_ = 0;
  std::string user_hash_;  // of the user's filters the rules were last made with
  bool updating_ = false;
  std::function<void()> on_scripts_;
  mutable std::string script_site_;  // whose script this is
  mutable std::wstring script_;
  bool strict_ = true;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
