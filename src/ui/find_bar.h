// The small bar that looks for text in the page. A window of its own, since the pages cover
// everything that the main one draws.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/accessible.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class FindBar {
 public:
  struct Callbacks {
    std::function<void(const std::wstring& text)> on_text;
    std::function<void(bool forward)> on_step;
    std::function<void()> on_close;
  };

  explicit FindBar(Painter& painter) : painter_(painter) {}
  ~FindBar();
  FindBar(const FindBar&) = delete;
  FindBar& operator=(const FindBar&) = delete;

  bool Create(HWND owner, HINSTANCE instance, Callbacks callbacks);
  // At the top right `corner` of the page, on the screen. What was looked for before is there,
  // selected.
  void Show(POINT corner, UINT dpi, const Theme& theme, bool motion);
  void MoveTo(POINT corner, UINT dpi);
  void Hide();
  void SetQuery(std::wstring text);     // without looking for it
  void SetFound(int index, int count);  // from 1; 0 for none
  bool HasFocus() const { return hwnd_ && GetFocus() == hwnd_; }
  bool visible() const { return visible_; }
  const std::wstring& text() const { return text_; }

 private:
  enum class Part { kNone, kPrevious, kNext, kClose };
  std::vector<AccessibleItem> AccessibleItems() const;

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  bool OnKey(UINT key);
  void OnChar(wchar_t c);
  void Copy() const;
  void Paste();
  void SetText(std::wstring text);
  void Click(Part part);
  void SetHover(Part part);
  void Arrange();
  void OnFrame();
  void Paint();
  void PaintButton(Part part, const wchar_t* glyph);
  RECT ButtonRect(Part part) const;
  Part HitTest(POINT point) const;
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  Callbacks callbacks_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  Theme theme_;
  UINT dpi_ = 96;
  std::wstring text_;
  bool selected_ = false;  // all of it: what is typed takes its place
  int index_ = 0;
  int count_ = 0;
  std::unique_ptr<Accessible> accessible_;
  Part hover_ = Part::kNone;
  Part pressed_ = Part::kNone;
  POINT corner_{};
  bool visible_ = false;
  bool motion_ = false;
  float shown_ = 0;  // from 0 to 1, as it comes and goes
  LONGLONG last_frame_ = 0;
  bool tracking_ = false;
};

}  // namespace sill
