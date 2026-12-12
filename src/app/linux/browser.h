// The Linux app: one window with an address field, and the page below it once there is an address.
// The engine starts with the first address, not with the window.
#pragma once

#include <memory>
#include <string>

#include "core/geometry.h"
#include "engine/cef/environment.h"
#include "engine/cef/quiet_delegate.h"
#include "engine/cef/tab_view.h"
#include "platform/ui_thread.h"
#include "ui/linux/address_field.h"
#include "ui/linux/main_window.h"

namespace sill {

struct BrowserOptions {
  std::wstring data_dir;
  std::wstring address;  // opened at once, when not empty
};

class Browser final : private QuietDelegate {
 public:
  Browser(UiThread& ui, BrowserOptions options);
  // Ends the engine, then the connection to X.
  ~Browser();
  Browser(const Browser&) = delete;
  Browser& operator=(const Browser&) = delete;

  // False when there is no X display. `ui` then has nothing to run.
  bool Start();

 private:
  void OnViewTitle(TabId id, std::wstring title) override;
  void OnViewUrl(TabId id, std::wstring url) override;
  void OnViewFocused() override;

  void Paint(Painter& painter);
  void Layout();
  Rect RowRect() const;
  Rect PageRect() const;
  void OnMouseDown(Point point, bool shift, unsigned long time);
  void OnFocus(bool focused);
  void Submit(const std::wstring& input);
  void EnterRows();
  void ShowFailure();
  void FocusPage();
  void PageHasKeys();
  void ShowAddress(const std::wstring& text);
  void RestartBlink();
  void ScheduleBlink(unsigned generation);
  void Close();

  UiThread& ui_;
  BrowserOptions options_;
  MainWindow window_;
  AddressField field_;
  std::unique_ptr<Environment> environment_;
  std::unique_ptr<TabView> view_;
  bool rows_ = false;        // the page layout, after the first address
  bool making_ = false;      // the view was asked for and has not come
  bool page_wants_ = false;  // who has the keys: the page, or else the field
  bool closing_ = false;
  std::wstring pending_url_;  // what the view opens once it is there
  std::wstring url_;          // the address of the page, as the field shows it
  unsigned blink_generation_ = 0;
  // Expires with this object, so what is posted or delayed finds it gone.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
