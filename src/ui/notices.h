// Notifications of sites: small cards at the bottom right of the screen.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/icon_cache.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

struct Notice {
  std::wstring title;
  std::wstring body;
  std::wstring site;  // its address
  bool stays = false;
  // Called once each, at most one of them.
  std::function<void()> clicked;
  std::function<void()> closed;
};

class Notices {
 public:
  Notices(Painter& painter, IconCache& icons) : painter_(painter), icons_(icons) {}
  ~Notices();
  Notices(const Notices&) = delete;
  Notices& operator=(const Notices&) = delete;

  bool Create(HINSTANCE instance);
  void SetAlways(bool always) { always_ = always; }  // for the tests
  // 0 when nothing may be shown now, such as over a game. The number is for Remove.
  uint32_t Show(Notice notice, UINT dpi, const Theme& theme);
  void Remove(uint32_t number);  // the page took it back
  void Clear();
  size_t count() const { return cards_.size(); }

 private:
  struct Card {
    uint32_t number = 0;
    HWND hwnd = nullptr;
    Notice notice;
    bool on_close = false;
    bool tracking = false;
    int alpha = 255;
    HoverFades fades;
    LONGLONG tick = 0;  // of the last step of the fades
    std::unique_ptr<Accessible> accessible;
  };

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  Card* Find(HWND hwnd);
  void End(HWND hwnd, bool clicked);
  void Arrange();
  void MakeAccessible(Card& card);
  void AimClose(HWND hwnd, Card& card);
  void Paint(HWND hwnd, const Card& card);
  RECT CloseRect() const;
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  IconCache& icons_;
  HINSTANCE instance_ = nullptr;
  std::vector<Card> cards_;  // the oldest first
  bool always_ = false;
  bool motion_ = false;
  uint32_t next_ = 1;
  Theme theme_;
  UINT dpi_ = 96;
};

}  // namespace sill
