#include "ui/linux/main_window.h"

#include <cairo.h>
#include <poll.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include "core/utf.h"
#include "ui/linux/clipboard.h"
#include "ui/linux/theme.h"

// Last: the X11 headers define macros with common names.
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo-xlib.h>

namespace sill {
namespace {

constexpr long kEventMask = KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                            Button1MotionMask | ExposureMask | StructureNotifyMask |
                            FocusChangeMask;
constexpr int kSettingsPercent = 108;  // the interface is drawn this much larger than the sizes

// Xlib's default handler ends the process, for errors that only mean a window went away.
int OnXError(Display* display, XErrorEvent* error) {
  char text[128] = "";
  XGetErrorText(display, error->error_code, text, sizeof text);
  std::fprintf(stderr, "sill: X error: %s (request %d.%d)\n", text, error->request_code,
               error->minor_code);
  return 0;
}

}  // namespace

struct MainWindow::Impl {
  ~Impl() { Destroy(); }

  bool Create(UiThread& thread, const std::wstring& title, Point size, Callbacks handlers);
  void Destroy();
  void InputMethod();
  int ReadDpi() const;
  void Invalidate();
  void Paint();
  void SetTitle(const std::wstring& title);
  void FocusSelf();
  void Hide();
  void SetClipboard(const std::wstring& text);
  void AskClipboard();
  void OnSelection(const XSelectionEvent& selection);
  void DrainLater();
  void OnReadable(short events);
  void Lost();
  void Drain();
  void Handle(XEvent& event);
  void OnKey(XKeyEvent& key);
  KeySym ShortcutKeysym(KeySym keysym, unsigned int keycode) const;

  UiThread* ui = nullptr;
  Callbacks callbacks;
  Painter painter;
  Display* display = nullptr;
  Window window = 0;
  int screen = 0;
  cairo_surface_t* surface = nullptr;
  XIM xim = nullptr;
  XIC xic = nullptr;
  Atom wm_protocols = 0;
  Atom wm_delete = 0;
  Atom net_wm_name = 0;
  Atom utf8_string = 0;
  Atom clipboard_atom = 0;
  Atom paste_property = 0;
  Atom incr = 0;
  unsigned long key_time = CurrentTime;  // of the last key event: what a paste is asked at
  std::unique_ptr<ClipboardOwner> clipboard;
  int width = 0;
  int height = 0;
  int dpi = 96;
  uint64_t watch = 0;
  bool paint_pending = false;
  bool draining = false;
  bool lost = false;  // the X server is gone: nothing may talk to it
  bool destroyed = false;
  bool resize_pending = false;
  int new_width = 0;
  int new_height = 0;
  // Expires with this object, so a paint posted late finds it gone.
  std::shared_ptr<int> token = std::make_shared<int>(0);
};

bool MainWindow::Impl::Create(UiThread& thread, const std::wstring& title, Point size,
                              Callbacks handlers) {
  ui = &thread;
  callbacks = std::move(handlers);
  // Before the first text: the font map reads the font list when it is made.
  painter.LoadFont();
  XInitThreads();
  // Before the engine starts: one line on stderr for an error, and on.
  XSetErrorHandler(OnXError);
  display = XOpenDisplay(nullptr);
  if (!display) {
    std::fprintf(stderr, "sill: cannot open the X display\n");
    return false;
  }
  screen = DefaultScreen(display);
  dpi = ReadDpi();
  width = (size.x * dpi + 48) / 96;
  height = (size.y * dpi + 48) / 96;

  XColor solid{};
  solid.red = static_cast<unsigned short>(kTheme.solid.r * 257);
  solid.green = static_cast<unsigned short>(kTheme.solid.g * 257);
  solid.blue = static_cast<unsigned short>(kTheme.solid.b * 257);
  solid.flags = DoRed | DoGreen | DoBlue;
  XAllocColor(display, DefaultColormap(display, screen), &solid);
  // The colour of the page before it paints, and the top left stays where it is when resized, so
  // a resize shows no flash.
  XSetWindowAttributes attributes{};
  attributes.background_pixel = solid.pixel;
  attributes.bit_gravity = NorthWestGravity;
  attributes.event_mask = kEventMask;
  window = XCreateWindow(display, RootWindow(display, screen), 0, 0, static_cast<unsigned>(width),
                         static_cast<unsigned>(height), 0, DefaultDepth(display, screen),
                         InputOutput, DefaultVisual(display, screen),
                         CWBackPixel | CWBitGravity | CWEventMask, &attributes);

  wm_protocols = XInternAtom(display, "WM_PROTOCOLS", False);
  wm_delete = XInternAtom(display, "WM_DELETE_WINDOW", False);
  net_wm_name = XInternAtom(display, "_NET_WM_NAME", False);
  utf8_string = XInternAtom(display, "UTF8_STRING", False);
  clipboard_atom = XInternAtom(display, "CLIPBOARD", False);
  paste_property = XInternAtom(display, "SILL_PASTE", False);
  incr = XInternAtom(display, "INCR", False);
  XSetWMProtocols(display, window, &wm_delete, 1);
  char name[] = "sill";
  char class_name[] = "Sill";
  XClassHint class_hint{name, class_name};
  XSetClassHint(display, window, &class_hint);
  XWMHints hints{};
  hints.flags = InputHint;
  hints.input = True;
  XSetWMHints(display, window, &hints);
  const long pid = static_cast<long>(getpid());
  XChangeProperty(display, window, XInternAtom(display, "_NET_WM_PID", False), XA_CARDINAL, 32,
                  PropModeReplace, reinterpret_cast<const unsigned char*>(&pid), 1);
  SetTitle(title);
  InputMethod();

  surface =
      cairo_xlib_surface_create(display, window, DefaultVisual(display, screen), width, height);
  XMapWindow(display, window);
  // The window must exist for the server before the engine, on its own connection, uses it.
  XSync(display, False);
  // Xlib reads events during its own round trips too, so Drain also runs after those.
  watch =
      ui->Watch(ConnectionNumber(display), POLLIN, [this](short events) { OnReadable(events); });
  DrainLater();
  Invalidate();
  return true;
}

void MainWindow::Impl::InputMethod() {
  if (!XSupportsLocale()) return;
  XSetLocaleModifiers("");
  xim = XOpenIM(display, nullptr, nullptr, nullptr);
  if (!xim) {
    // The one named by the environment is not there: the built-in one still composes.
    XSetLocaleModifiers("@im=none");
    xim = XOpenIM(display, nullptr, nullptr, nullptr);
  }
  if (!xim) return;
  xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, window,
                  XNFocusWindow, window, nullptr);
  if (!xic) {
    XCloseIM(xim);
    xim = nullptr;
    return;
  }
  unsigned long mask = 0;
  XGetICValues(xic, XNFilterEvents, &mask, nullptr);
  XSelectInput(display, window, kEventMask | static_cast<long>(mask));
}

int MainWindow::Impl::ReadDpi() const {
  double screen_dpi = 96;
  if (const char* const resources = XResourceManagerString(display)) {
    const char* const at = std::strstr(resources, "Xft.dpi:");
    if (at && (at == resources || at[-1] == '\n')) {
      char* end = nullptr;
      const double value = std::strtod(at + 8, &end);
      if (end != at + 8 && value >= 48 && value <= 960) screen_dpi = value;
    }
  }
  return static_cast<int>(std::lround(screen_dpi * kSettingsPercent / 100));
}

void MainWindow::Impl::Destroy() {
  if (destroyed) return;
  destroyed = true;
  token.reset();
  if (watch) ui->Unwatch(watch);
  watch = 0;
  clipboard.reset();
  // With the server gone, any call would end the process: leave it all to the exit.
  if (lost || !display) return;
  if (xic) XDestroyIC(xic);
  if (xim) XCloseIM(xim);
  if (surface) cairo_surface_destroy(surface);
  XDestroyWindow(display, window);
  XCloseDisplay(display);
  display = nullptr;
}

void MainWindow::Impl::Invalidate() {
  if (paint_pending || destroyed || lost || !display) return;
  paint_pending = true;
  ui->Post([this, alive = std::weak_ptr<int>(token)] {
    if (!alive.expired()) Paint();
  });
}

void MainWindow::Impl::Paint() {
  paint_pending = false;
  if (destroyed || lost || !callbacks.on_paint) return;
  cairo_t* const target = cairo_create(surface);
  // Drawn aside and put on the window at once, so nothing half drawn is seen.
  cairo_push_group(target);
  painter.Begin(target);
  callbacks.on_paint(painter);
  painter.End();
  cairo_pop_group_to_source(target);
  cairo_paint(target);
  cairo_destroy(target);
  cairo_surface_flush(surface);
  Drain();
}

void MainWindow::Impl::SetTitle(const std::wstring& title) {
  if (destroyed || lost || !display) return;
  const std::string text = ToUtf8(title);
  Xutf8SetWMProperties(display, window, text.c_str(), text.c_str(), nullptr, 0, nullptr, nullptr,
                       nullptr);
  XChangeProperty(display, window, net_wm_name, utf8_string, 8, PropModeReplace,
                  reinterpret_cast<const unsigned char*>(text.data()),
                  static_cast<int>(text.size()));
  XFlush(display);
  DrainLater();
}

// A call that may come from inside an engine callback does not handle events itself. Xlib may have
// read some during the call, and then the connection's fd does not wake the loop for them.
void MainWindow::Impl::DrainLater() {
  ui->Post([this, alive = std::weak_ptr<int>(token)] {
    if (!alive.expired()) Drain();
  });
}

void MainWindow::Impl::FocusSelf() {
  if (destroyed || lost || !display) return;
  // XSetInputFocus on a window that is not on the screen is a BadMatch.
  XWindowAttributes attributes{};
  if (XGetWindowAttributes(display, window, &attributes) && attributes.map_state == IsViewable) {
    // Always the current time: an older one is refused once the engine has taken the focus.
    XSetInputFocus(display, window, RevertToParent, CurrentTime);
  }
  Drain();
}

void MainWindow::Impl::Hide() {
  if (destroyed || lost || !display) return;
  XUnmapWindow(display, window);
  XFlush(display);
  DrainLater();
}

void MainWindow::Impl::SetClipboard(const std::wstring& text) {
  if (destroyed || lost) return;
  if (!clipboard) clipboard = std::make_unique<ClipboardOwner>();
  clipboard->SetText(ToUtf8(text));
}

void MainWindow::Impl::AskClipboard() {
  if (destroyed || lost || !display) return;
  XConvertSelection(display, clipboard_atom, utf8_string, paste_property, window, key_time);
  XFlush(display);
  DrainLater();
}

// The answer to AskClipboard. The owner that cannot give UTF-8 is asked once more for Latin-1.
void MainWindow::Impl::OnSelection(const XSelectionEvent& selection) {
  if (selection.selection != clipboard_atom) return;
  if (selection.property == None) {
    if (selection.target == utf8_string) {
      XConvertSelection(display, clipboard_atom, XA_STRING, paste_property, window, key_time);
      XFlush(display);
    }
    return;
  }
  if (selection.property != paste_property) return;
  Atom type = None;
  int format = 0;
  unsigned long count = 0;
  unsigned long after = 0;
  unsigned char* data = nullptr;
  // Up to 256 KB, far more than an address.
  if (XGetWindowProperty(display, window, paste_property, 0, 65536, False, AnyPropertyType, &type,
                         &format, &count, &after, &data) != Success) {
    return;
  }
  // Deleted here because the read deletes only what it read whole. Not for INCR: deleting it would
  // ask the owner to start sending in parts, which nobody here reads.
  if (type != incr) {
    XDeleteProperty(display, window, paste_property);
    XFlush(display);
  }
  if (data && type != incr && format == 8 && count > 0) {
    const std::string bytes(reinterpret_cast<const char*>(data), count);
    std::wstring text;
    if (selection.target == XA_STRING) {
      // Latin-1 is the first block of Unicode.
      for (const char letter : bytes)
        text += static_cast<wchar_t>(static_cast<unsigned char>(letter));
    } else {
      text = FromUtf8(bytes);
    }
    if (callbacks.on_paste) callbacks.on_paste(std::move(text));
  }
  if (data) XFree(data);
}

void MainWindow::Impl::OnReadable(short events) {
  if (destroyed) return;
  if (events & (POLLERR | POLLHUP | POLLNVAL)) {
    watch = 0;  // the source is dropped by itself
    Lost();
    return;
  }
  Drain();
}

void MainWindow::Impl::Lost() {
  if (lost) return;
  lost = true;
  if (callbacks.on_close) callbacks.on_close();
}

void MainWindow::Impl::Drain() {
  if (draining || destroyed || lost) return;
  draining = true;
  while (!destroyed && XPending(display) > 0) {
    XEvent event;
    XNextEvent(display, &event);
    if (!XFilterEvent(&event, None)) Handle(event);
  }
  draining = false;
  if (destroyed) return;
  // Only the last size of a batch counts.
  if (resize_pending) {
    resize_pending = false;
    if (new_width != width || new_height != height) {
      width = new_width;
      height = new_height;
      cairo_xlib_surface_set_size(surface, width, height);
      if (callbacks.on_resize) callbacks.on_resize();
      Invalidate();
    }
  }
  if (!destroyed) XFlush(display);
}

void MainWindow::Impl::Handle(XEvent& event) {
  switch (event.type) {
    case ConfigureNotify:
      resize_pending = true;
      new_width = event.xconfigure.width;
      new_height = event.xconfigure.height;
      break;
    case Expose:
      if (event.xexpose.count == 0) Invalidate();
      break;
    case KeyPress:
      key_time = event.xkey.time;
      OnKey(event.xkey);
      break;
    case SelectionNotify:
      OnSelection(event.xselection);
      break;
    case ButtonPress:
      if (event.xbutton.button == Button1 && callbacks.on_mouse_down) {
        callbacks.on_mouse_down({event.xbutton.x, event.xbutton.y},
                                (event.xbutton.state & ShiftMask) != 0, event.xbutton.time);
      }
      break;
    case ButtonRelease:
      if (event.xbutton.button == Button1 && callbacks.on_mouse_up) callbacks.on_mouse_up();
      break;
    case MotionNotify:
      if (callbacks.on_mouse_drag) callbacks.on_mouse_drag({event.xmotion.x, event.xmotion.y});
      break;
    case FocusIn:
    case FocusOut: {
      // Not a grab, nor the pointer entering, nor the focus going down to our child (the page):
      // that one is told as Virtual. Focus moving between the page and this window is told as
      // Inferior, and it counts: the keys and the input context really change owner.
      const bool in = event.type == FocusIn;
      if (event.xfocus.mode == NotifyGrab || event.xfocus.mode == NotifyUngrab ||
          event.xfocus.detail == NotifyPointer ||
          (in && (event.xfocus.detail == NotifyVirtual ||
                  event.xfocus.detail == NotifyNonlinearVirtual))) {
        break;
      }
      if (xic) {
        if (in) {
          XSetICFocus(xic);
        } else {
          XUnsetICFocus(xic);
        }
      }
      if (callbacks.on_focus) callbacks.on_focus(in);
      break;
    }
    case MappingNotify:
      XRefreshKeyboardMapping(&event.xmapping);
      break;
    case ClientMessage:
      if (event.xclient.message_type == wm_protocols &&
          static_cast<Atom>(event.xclient.data.l[0]) == wm_delete && callbacks.on_close) {
        callbacks.on_close();
      }
      break;
    default:
      break;
  }
}

// A shortcut works in any layout: a key whose keysym is not Latin counts as what it is on the
// first group of the keyboard.
KeySym MainWindow::Impl::ShortcutKeysym(KeySym keysym, unsigned int keycode) const {
  // Latin-1, and the function, keypad and modifier keys.
  if (keysym < 0x100 || (keysym >= 0xfd00 && keysym <= 0xffff)) return keysym;
  const KeySym base = XkbKeycodeToKeysym(display, static_cast<KeyCode>(keycode), 0, 0);
  return base != NoSymbol && base < 0x100 ? base : keysym;
}

void MainWindow::Impl::OnKey(XKeyEvent& key) {
  KeySym keysym = NoSymbol;
  std::wstring text;
  if (xic) {
    Status status = 0;
    std::string bytes(64, '\0');
    int length = Xutf8LookupString(xic, &key, bytes.data(), static_cast<int>(bytes.size()), &keysym,
                                   &status);
    if (status == XBufferOverflow) {
      bytes.resize(static_cast<size_t>(length));
      length = Xutf8LookupString(xic, &key, bytes.data(), static_cast<int>(bytes.size()), &keysym,
                                 &status);
    }
    if (status != XLookupKeySym && status != XLookupBoth) keysym = NoSymbol;
    if (status == XLookupChars || status == XLookupBoth) {
      bytes.resize(static_cast<size_t>(length));
      text = FromUtf8(bytes);
    }
  } else {
    char buffer[64];
    const int length = XLookupString(&key, buffer, sizeof buffer, &keysym, nullptr);
    // Latin-1 is the first block of Unicode.
    for (int i = 0; i < length; ++i)
      text += static_cast<wchar_t>(static_cast<unsigned char>(buffer[i]));
  }
  const bool ctrl = (key.state & ControlMask) != 0;
  const bool shift = (key.state & ShiftMask) != 0;
  const bool alt = (key.state & Mod1Mask) != 0;
  if (keysym != NoSymbol && callbacks.on_key &&
      callbacks.on_key(ShortcutKeysym(keysym, key.keycode), ctrl, shift)) {
    return;
  }
  // A combination with Ctrl or Alt never types, and a control character is not text.
  if (ctrl || alt || text.empty() || !callbacks.on_text) return;
  if (text.front() < 0x20 || text.front() == 0x7f) return;
  callbacks.on_text(std::move(text));
}

MainWindow::MainWindow() : impl_(std::make_unique<Impl>()) {}

MainWindow::~MainWindow() = default;

bool MainWindow::Create(UiThread& ui, const std::wstring& title, Point size, Callbacks callbacks) {
  return impl_->Create(ui, title, size, std::move(callbacks));
}

NativeWindow MainWindow::id() const { return impl_->window; }

Rect MainWindow::ClientRect() const { return {0, 0, impl_->width, impl_->height}; }

int MainWindow::dpi() const { return impl_->dpi; }

Painter& MainWindow::painter() { return impl_->painter; }

void MainWindow::Invalidate() { impl_->Invalidate(); }

void MainWindow::SetTitle(const std::wstring& title) { impl_->SetTitle(title); }

void MainWindow::FocusSelf() { impl_->FocusSelf(); }

void MainWindow::Hide() { impl_->Hide(); }

void MainWindow::SetClipboard(const std::wstring& text) { impl_->SetClipboard(text); }

void MainWindow::AskClipboard() { impl_->AskClipboard(); }

void MainWindow::Destroy() { impl_->Destroy(); }

}  // namespace sill
