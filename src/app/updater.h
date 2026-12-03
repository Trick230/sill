// Newer versions of Sill, for a copy that was installed. Off while no address and key are built in.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "app/install.h"
#include "core/update.h"
#include "platform/ui_thread.h"

namespace sill {

class Updater {
 public:
  struct Config {
    std::wstring url;  // of the folder with the list; empty for none
    std::string key;   // that signs it, as X.509 writes it
    InstallPlaces places;
    std::wstring mark;  // a file that says when it was last looked for
    unsigned delay_ms = 0;
    std::wstring arguments;  // for the program that puts it in place
    std::function<void()> on_ready;
  };
  // Where they come from, when there are any.
  static std::wstring BuiltInUrl();
  static std::string BuiltInKey();

  explicit Updater(UiThread& ui_thread) : ui_thread_(ui_thread) {}
  Updater(const Updater&) = delete;
  Updater& operator=(const Updater&) = delete;

  void Start(Config config);
  const std::string& ready() const { return list_.version; }  // what was brought, or empty
  // When Sill ends: the new program waits for that, and takes its place.
  void Apply();

 private:
  void Look();

  UiThread& ui_thread_;
  Config config_;
  UpdateList list_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

// What the new program does, from where it was brought to. `before` is the process that ends.
bool FinishUpdate(const InstallPlaces& places, unsigned long before);

}  // namespace sill
