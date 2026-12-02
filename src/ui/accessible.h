// What screen readers and other tools of UI Automation see of a window that Sill draws itself: a
// flat list of parts, asked for only while such a tool asks. Nothing runs when none does.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sill {

// Control types of UI Automation for a window as a whole, from UIAutomationClient.h.
inline constexpr int kAccessibleMenu = 50009;
inline constexpr int kAccessibleList = 50008;

enum class AccessibleRole { kButton, kTabItem, kListItem, kMenuItem, kText, kHeading, kSwitch };

struct AccessibleItem {
  // Which part it is, the same while it is there: kind of part and which one of the kind.
  int kind = 0;
  int which = 0;
  AccessibleRole role = AccessibleRole::kButton;
  std::wstring name{};
  std::wstring help{};  // said after the name: a shortcut, an address
  RECT rect{};          // of the client area
  bool selected = false;
  bool on = false;  // of a switch
  bool offscreen = false;
  bool enabled = true;

  bool Is(const AccessibleItem& other) const { return kind == other.kind && which == other.which; }
};

class Accessible {
 public:
  struct Source {
    std::function<std::vector<AccessibleItem>()> items;
    std::function<void(const AccessibleItem& item)> invoke;  // as a click on it would
    // The part that has the keyboard, when it is one of these.
    std::function<std::optional<AccessibleItem>()> focus;
  };

  // `role` is the control type of the window itself, 0 for that of the host window.
  Accessible(HWND hwnd, int role, Source source);
  ~Accessible();  // tools still holding parts find them gone
  Accessible(const Accessible&) = delete;
  Accessible& operator=(const Accessible&) = delete;

  // WM_GETOBJECT, and the invokes it posts to itself: they never run inside a call of a tool.
  bool OnMessage(UINT message, WPARAM wparam, LPARAM lparam, LRESULT* result);
  // The parts changed: they are read again at the next question.
  void Changed();
  // The keyboard is on another part, or a menu opened. Cheap when no tool listens.
  void FocusChanged();
  void Opened();  // of a menu
  // Said by a screen reader without moving to it: something that came, or a result. `added` for the
  // former.
  void Announce(const std::wstring& text, bool added);

  struct State;

 private:
  void MakeRoot();

  std::shared_ptr<State> state_;
};

}  // namespace sill
