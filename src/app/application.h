// The process: what every window shares, and the window.
#pragma once

#include <windows.h>

#include <map>
#include <memory>
#include <string>

#include "app/options.h"
#include "app/single_instance.h"
#include "app/updater.h"
#include "core/settings.h"
#include "core/spaces.h"
#include "engine/downloads.h"
#include "engine/engine.h"
#include "platform/ui_thread.h"

namespace sill {

class BrowserWindow;

class Application {
 public:
  explicit Application(Options options);
  ~Application();
  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;

  int Run(HINSTANCE instance, int show_command);

  // What the windows share. Each works on these at once, so that none has an older copy.
  struct Shared {
    Shared(Options given, Application& app);

    Options options;
    std::wstring settings_path;
    Settings settings;
    std::wstring spaces_path;
    std::wstring next_path;
    std::wstring erase_path;
    Spaces spaces;
    std::map<SpaceId, std::string> sessions;  // of spaces that were opened, as they were saved
    SingleInstance instance;
    UiThread ui_thread;
    Downloads downloads;
    Engine engine;
    Updater updater;
    bool ending = false;  // with Windows, which does not wait
  };
  Shared& shared() { return shared_; }

 private:
  Engine::Config EngineConfig(const Options& options, const Settings& settings);
  void LoadSpaces();
  void ConnectDownloads();
  void StartUpdater();

  Shared shared_;
  std::unique_ptr<BrowserWindow> window_;
};

}  // namespace sill
