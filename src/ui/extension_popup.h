// The small page of an extension, in a card as large as it asks for.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "engine/extension_view.h"
#include "ui/theme.h"

namespace sill {

class ExtensionPopup {
 public:
  struct Callbacks {
    // Makes a view in the window, of the store that is in front.
    std::function<bool(HWND parent, ExtensionView::Events events,
                       std::function<void(std::unique_ptr<ExtensionView>)> made)>
        make_view;
    std::function<void(std::wstring url)> on_open;  // in a tab
    std::function<void()> on_hidden;                // of a side panel, closed by itself or by Hide
  };

  ExtensionPopup() = default;
  ~ExtensionPopup();
  ExtensionPopup(const ExtensionPopup&) = delete;
  ExtensionPopup& operator=(const ExtensionPopup&) = delete;

  bool Create(HWND owner, HINSTANCE instance, Callbacks callbacks);
  // As a side panel instead: a part of the window, as high as the pages, that stays until it is
  // closed. `rect` is of the client area of `parent`.
  bool CreateDocked(HWND parent, HINSTANCE instance, Callbacks callbacks);
  void ShowDocked(const std::wstring& url, const RECT& rect);
  void MoveDocked(const RECT& rect);
  const std::wstring& url() const { return url_; }
  // `corner` is of the screen: the bottom left, or the bottom right.
  void Show(const std::wstring& url, POINT corner, bool at_right, bool below, int room, UINT dpi,
            const Theme& theme);
  void Hide();
  bool visible() const { return visible_; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void OnMade(std::unique_ptr<ExtensionView> view, const std::wstring& url);
  ExtensionView::Events EventsFor(const std::wstring& url);
  void Measure();
  void SetSize(int width, int height);  // in pixels of the page

  Callbacks callbacks_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  std::unique_ptr<ExtensionView> view_;
  POINT corner_{};
  bool at_right_ = false;
  bool below_ = false;
  int room_ = 0;
  UINT dpi_ = 96;
  bool visible_ = false;
  bool docked_ = false;
  std::wstring url_;  // of what is shown
  int measured_ = 0;
  std::shared_ptr<int> alive_;  // of what is shown
};

}  // namespace sill
