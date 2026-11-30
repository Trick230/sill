// Wires the model, the engine and the window together, and keeps the session saved.
#pragma once

#include <windows.h>

#include <string>

#include "app/options.h"
#include "app/single_instance.h"
#include "core/tab_model.h"
#include "engine/tab_host.h"
#include "platform/ui_thread.h"
#include "ui/main_window.h"

namespace sill {

class Application : public TabModelObserver {
 public:
  explicit Application(Options options);
  Application(const Application&) = delete;
  Application& operator=(const Application&) = delete;

  int Run(HINSTANCE instance, int show_command);

  // TabModelObserver
  void OnTabsChanged() override;
  void OnActiveTabChanged(TabId, TabId) override {}
  void OnTabClosing(TabId) override {}

 private:
  void RestoreSession();
  void SaveSession();
  void OnCommand(Command command);
  void OnInput(const std::wstring& text);
  void OnClosing();
  void OnLowMemory();
  bool OnMessage(UINT message, WPARAM wparam, LRESULT* result);
  bool OnTimer(UINT_PTR timer);
  bool OnTestMessage(UINT message, WPARAM wparam, LRESULT* result);

  Options options_;
  std::wstring session_path_;
  SingleInstance instance_;
  UiThread ui_thread_;
  TabModel model_;
  TabHost host_;
  MainWindow window_;
  bool running_ = false;  // the session is restored and the window is not closing
  bool save_pending_ = false;
  bool maintaining_ = false;
};

}  // namespace sill
