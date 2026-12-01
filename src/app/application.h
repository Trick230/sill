// Wires the model, the engine and the window together, and keeps the session saved.
#pragma once

#include <windows.h>

#include <string>

#include "app/options.h"
#include "app/pages.h"
#include "app/single_instance.h"
#include "core/settings.h"
#include "core/tab_model.h"
#include "engine/downloads.h"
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
  // Asks first when a page has something that would be lost.
  void OnCloseAsked();
  void OnClosing();
  void OnPageShown();
  void OpenInternal(const wchar_t* url);
  void ShowPopover(InternalPage page);
  void OnPopover(Popover::Part part, size_t index);
  void OpenBookmark(std::wstring url, bool background);
  void ApplySettings();
  TabHost::Config HostConfig();
  void OnLowMemory();
  bool OnMessage(UINT message, WPARAM wparam, LRESULT* result);
  bool OnTimer(UINT_PTR timer);
  bool OnTestMessage(UINT message, WPARAM wparam, LRESULT* result);

  Options options_;
  std::wstring settings_path_;
  Settings settings_;
  std::wstring session_path_;
  SingleInstance instance_;
  UiThread ui_thread_;
  Downloads downloads_;
  Pages pages_;
  TabModel model_;
  TabHost host_;
  MainWindow window_;
  TabId shown_tab_ = kNoTab;  // whose page of Sill is in front
  InternalPage shown_page_ = InternalPage::kNone;
  bool closing_ = false;  // pages are asked whether they have something to lose
  bool running_ = false;  // the session is restored and the window is not closing
  bool save_pending_ = false;
  bool maintaining_ = false;
};

}  // namespace sill
