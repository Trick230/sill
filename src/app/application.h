// The process: what every window shares, and the windows.
#pragma once

#include <windows.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app/options.h"
#include "app/single_instance.h"
#include "app/updater.h"
#include "core/path.h"
#include "core/settings.h"
#include "core/spaces.h"
#include "core/tab_model.h"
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
    TabId next_tab = 1;                       // no two tabs are the same, whatever their windows
    SingleInstance instance;
    UiThread ui_thread;
    Downloads downloads;
    Engine engine;
    Updater updater;
    bool ending = false;  // with Windows, which does not wait
  };
  Shared& shared() { return shared_; }

  // That has the tabs of a space, in front or not; null for none.
  BrowserWindow* WindowOf(SpaceId space) const;
  BrowserWindow* WindowOfTab(TabId id) const;
  bool IsLast(const BrowserWindow* window) const;
  // With the space in front, which is taken from the window that has it.
  void OpenWindow(SpaceId space, int show_command);
  void OnWindowActivated(BrowserWindow* window);
  void OnWindowClosed(BrowserWindow* window);  // the last ends Sill
  std::vector<BrowserWindow*> Open() const;    // those that are not closed
  // What is open now, for the next start.
  void SaveWindows();

 private:
  Engine::Config EngineConfig(const Options& options, const Settings& settings);
  void LoadSpaces();
  void ConnectDownloads();
  void StartUpdater();
  void OnLowMemory();
  void RestoreWindows();
  std::wstring WindowsPath() const { return JoinPath(shared_.options.data_dir, L"windows.txt"); }
  BrowserWindow* FrontWindow() const;
  BrowserWindow* WindowAt(HWND hwnd) const;  // that it is in, or belongs to

  Shared shared_;
  HINSTANCE instance_ = nullptr;
  bool starting_ = true;  // the windows of the last time are not all here yet
  // One that was closed is only hidden, as what it waits for may still come.
  std::vector<std::unique_ptr<BrowserWindow>> windows_;
  BrowserWindow* front_ = nullptr;  // the last that was active
};

}  // namespace sill
