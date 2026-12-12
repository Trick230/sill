#include "ui/linux/clipboard.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "core/utf.h"

// Last: the X11 headers define macros with common names.
#include <X11/Xatom.h>
#include <X11/Xlib.h>

namespace sill {
namespace {

// How long SetText waits for the new thread to take the selection.
constexpr int kTakeLimitMs = 500;

// Tells SetText once that the selection was taken, or that it never will be.
class ReadySignal {
 public:
  explicit ReadySignal(int fd) : fd_(fd) {}
  ~ReadySignal() { Send(); }
  ReadySignal(const ReadySignal&) = delete;
  ReadySignal& operator=(const ReadySignal&) = delete;

  void Send() {
    if (sent_) return;
    sent_ = true;
    const uint64_t one = 1;
    static_cast<void>(write(fd_, &one, sizeof one));
  }

 private:
  int fd_;
  bool sent_ = false;
};

enum class Wake { kEvents, kStop, kLost };

// Waits for the connection to have something, or for the stop request. Nothing is read from the
// display here, so a lost connection is seen before Xlib could end the process on it.
Wake WaitFor(Display* display, int stop_fd) {
  pollfd fds[2] = {{stop_fd, POLLIN, 0}, {ConnectionNumber(display), POLLIN, 0}};
  int ready = 0;
  do {
    ready = poll(fds, 2, -1);
  } while (ready < 0 && errno == EINTR);
  if (ready < 0) return Wake::kLost;
  if (fds[0].revents != 0) return Wake::kStop;
  if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL)) return Wake::kLost;
  return Wake::kEvents;
}

// What the thread has of the connection, all of it its own.
struct Server {
  Display* display = nullptr;
  Window window = 0;
  std::string text;
  std::optional<std::string> latin1;  // the text as STRING, when all of it fits
  unsigned long time = 0;
  Atom clipboard = 0;
  Atom targets = 0;
  Atom timestamp = 0;
  Atom utf8_string = 0;
  Atom plain_utf8 = 0;
  Atom text_atom = 0;

  void Answer(const XSelectionRequestEvent& request);
};

void Server::Answer(const XSelectionRequestEvent& request) {
  Atom property = None;
  if (request.selection == clipboard) {
    // An old client names no property: the target atom stands for it.
    const Atom wanted = request.property != None ? request.property : request.target;
    const Atom target = request.target;
    if (target == targets) {
      std::vector<Atom> list = {targets, timestamp, utf8_string, plain_utf8, text_atom};
      if (latin1) list.push_back(XA_STRING);
      XChangeProperty(display, request.requestor, wanted, XA_ATOM, 32, PropModeReplace,
                      reinterpret_cast<const unsigned char*>(list.data()),
                      static_cast<int>(list.size()));
      property = wanted;
    } else if (target == timestamp) {
      const long value = static_cast<long>(time);
      XChangeProperty(display, request.requestor, wanted, XA_INTEGER, 32, PropModeReplace,
                      reinterpret_cast<const unsigned char*>(&value), 1);
      property = wanted;
    } else if (target == utf8_string || target == plain_utf8 || target == text_atom) {
      XChangeProperty(display, request.requestor, wanted,
                      target == text_atom ? utf8_string : target, 8, PropModeReplace,
                      reinterpret_cast<const unsigned char*>(text.data()),
                      static_cast<int>(text.size()));
      property = wanted;
    } else if (target == XA_STRING && latin1) {
      XChangeProperty(display, request.requestor, wanted, XA_STRING, 8, PropModeReplace,
                      reinterpret_cast<const unsigned char*>(latin1->data()),
                      static_cast<int>(latin1->size()));
      property = wanted;
    }
  }
  XEvent reply{};
  reply.xselection.type = SelectionNotify;
  reply.xselection.requestor = request.requestor;
  reply.xselection.selection = request.selection;
  reply.xselection.target = request.target;
  reply.xselection.property = property;
  reply.xselection.time = request.time;
  XSendEvent(display, request.requestor, False, NoEventMask, &reply);
  XFlush(display);
}

std::optional<std::string> ToLatin1(const std::string& utf8) {
  std::string out;
  for (const wchar_t unit : FromUtf8(utf8)) {
    if (unit >= 0x100) return std::nullopt;
    out += static_cast<char>(unit);
  }
  return out;
}

// Ends when asked to (stop_fd), when another program takes the selection, or with the connection.
// Every way out closes the display, except the lost connection: Xlib would end the process on it.
void Serve(int stop_fd, int ready_fd, std::string text) {
  ReadySignal ready(ready_fd);
  Display* const display = XOpenDisplay(nullptr);
  if (!display) return;
  Server server;
  server.display = display;
  server.latin1 = ToLatin1(text);
  server.text = std::move(text);
  server.clipboard = XInternAtom(display, "CLIPBOARD", False);
  server.targets = XInternAtom(display, "TARGETS", False);
  server.timestamp = XInternAtom(display, "TIMESTAMP", False);
  server.utf8_string = XInternAtom(display, "UTF8_STRING", False);
  server.plain_utf8 = XInternAtom(display, "text/plain;charset=utf-8", False);
  server.text_atom = XInternAtom(display, "TEXT", False);
  const Atom stamp = XInternAtom(display, "SILL_CLIPBOARD_TIME", False);

  server.window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
  XSelectInput(display, server.window, PropertyChangeMask);
  // A zero-length append changes nothing but tells the server's time, for the new owner.
  XChangeProperty(display, server.window, stamp, XA_STRING, 8, PropModeAppend, nullptr, 0);
  XFlush(display);

  bool lost = false;
  bool owner = false;
  bool timed = false;
  bool done = false;
  while (!done) {
    while (!done && XPending(display) > 0) {
      XEvent event;
      XNextEvent(display, &event);
      if (event.type == PropertyNotify && !timed && event.xproperty.window == server.window &&
          event.xproperty.atom == stamp && event.xproperty.state == PropertyNewValue) {
        timed = true;
        server.time = event.xproperty.time;
        XSetSelectionOwner(display, server.clipboard, server.window, server.time);
        owner = XGetSelectionOwner(display, server.clipboard) == server.window;
        if (!owner) done = true;
        ready.Send();
      } else if (event.type == SelectionRequest && owner) {
        server.Answer(event.xselectionrequest);
      } else if (event.type == SelectionClear &&
                 event.xselectionclear.selection == server.clipboard) {
        done = true;
      }
    }
    if (done) break;
    const Wake wake = WaitFor(display, stop_fd);
    if (wake == Wake::kLost) {
      lost = true;
      break;
    }
    if (wake == Wake::kStop) break;
  }
  if (lost) return;
  XDestroyWindow(display, server.window);
  XCloseDisplay(display);
}

}  // namespace

struct ClipboardOwner::Run {
  Run() = default;
  ~Run();
  Run(const Run&) = delete;
  Run& operator=(const Run&) = delete;

  int stop_fd = -1;
  int ready_fd = -1;
  std::thread thread;
};

ClipboardOwner::Run::~Run() {
  if (thread.joinable()) {
    const uint64_t one = 1;
    static_cast<void>(write(stop_fd, &one, sizeof one));
    thread.join();
  }
  if (stop_fd >= 0) close(stop_fd);
  if (ready_fd >= 0) close(ready_fd);
}

ClipboardOwner::ClipboardOwner() = default;

ClipboardOwner::~ClipboardOwner() = default;

void ClipboardOwner::SetText(std::string utf8) {
  if (utf8.empty()) return;
  auto next = std::make_unique<Run>();
  next->stop_fd = eventfd(0, EFD_CLOEXEC);
  next->ready_fd = eventfd(0, EFD_CLOEXEC);
  if (next->stop_fd < 0 || next->ready_fd < 0) return;
  next->thread = std::thread(Serve, next->stop_fd, next->ready_fd, std::move(utf8));
  // The thread needs nothing of this one, so the wait cannot lock. The earlier owner ends only
  // after it: the selection is never without one, which a clipboard manager would fill.
  pollfd ready = {next->ready_fd, POLLIN, 0};
  while (poll(&ready, 1, kTakeLimitMs) < 0 && errno == EINTR) {
  }
  run_ = std::move(next);
}

}  // namespace sill
