// The small page of an extension, in a card as large as it asks for.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "engine/com.h"
#include "ui/theme.h"

namespace sill {

class ExtensionPopup {
 public:
  struct Callbacks {
    // Makes a view in the window, of the store that is in front.
    std::function<bool(HWND parent, std::function<void(ICoreWebView2Controller*)> made)> make_view;
    std::function<void(std::wstring url)> on_open;  // in a tab
  };

  ExtensionPopup() = default;
  ~ExtensionPopup();
  ExtensionPopup(const ExtensionPopup&) = delete;
  ExtensionPopup& operator=(const ExtensionPopup&) = delete;

  bool Create(HWND owner, HINSTANCE instance, Callbacks callbacks);
  // `corner` is of the screen: the bottom left, or the bottom right.
  void Show(const std::wstring& url, POINT corner, bool at_right, bool below, int room, UINT dpi,
            const Theme& theme);
  void Hide();
  bool visible() const { return visible_; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void OnMade(ICoreWebView2Controller* controller, const std::wstring& url);
  void Measure();
  void SetSize(int width, int height);  // in pixels of the page

  Callbacks callbacks_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  ComPtr<ICoreWebView2Controller> controller_;
  ComPtr<ICoreWebView2> view_;
  POINT corner_{};
  bool at_right_ = false;
  bool below_ = false;
  int room_ = 0;
  UINT dpi_ = 96;
  bool visible_ = false;
  int measured_ = 0;
  std::shared_ptr<int> alive_;  // of what is shown
};

}  // namespace sill
