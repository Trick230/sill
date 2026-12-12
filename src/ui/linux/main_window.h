// The one window of the Linux app, on its own X11 connection (not the engine's). Painting, keys and
// the mouse come through callbacks, all on the UI thread, from the glib loop.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "core/geometry.h"
#include "platform/native_window.h"
#include "platform/ui_thread.h"
#include "ui/linux/painter.h"

namespace sill {

class MainWindow {
 public:
  struct Callbacks {
    std::function<void(Painter&)> on_paint;
    std::function<void()> on_resize;
    std::function<void(Point, bool shift, unsigned long time)> on_mouse_down;
    std::function<void(Point)> on_mouse_drag;
    std::function<void()> on_mouse_up;
    // False when the key is not used: its text is then typed. `keysym` is that of the Latin layout
    // when the one in use has none, so shortcuts work in any layout.
    std::function<bool(unsigned long keysym, bool ctrl, bool shift)> on_key;
    std::function<void(std::wstring)> on_text;
    // What AskClipboard asked for, when there is some.
    std::function<void(std::wstring)> on_paste;
    std::function<void(bool)> on_focus;
    // The user closed the window, or the X server is gone.
    std::function<void()> on_close;
  };

  MainWindow();
  ~MainWindow();
  MainWindow(const MainWindow&) = delete;
  MainWindow& operator=(const MainWindow&) = delete;

  // `size` is in device-independent pixels (x is the width). False when there is no X display.
  bool Create(UiThread& ui, const std::wstring& title, Point size, Callbacks callbacks);

  NativeWindow id() const;
  Rect ClientRect() const;
  int dpi() const;
  Painter& painter();

  // Asks for a paint, once however often it is called.
  void Invalidate();
  void SetTitle(const std::wstring& title);
  // Takes the keyboard, when the window is on the screen.
  void FocusSelf();
  void Hide();
  // Makes this the text of the CLIPBOARD, served for as long as no other program takes it.
  void SetClipboard(const std::wstring& text);
  // Asks for the CLIPBOARD, to come through on_paste. Use it while handling a key.
  void AskClipboard();
  // Closes the X connection. Nothing of the window may be used after it.
  void Destroy();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace sill
