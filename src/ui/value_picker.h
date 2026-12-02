// A calendar, a time or a colour, under the control of the page that it is for.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/calendar.h"
#include "core/pick.h"
#include "ui/accessible.h"
#include "ui/hover_fades.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class ValuePicker {
 public:
  // With `last` it is over. Without a value when nothing was chosen.
  using Put = std::function<void(const std::optional<std::wstring>& value, bool last)>;

  explicit ValuePicker(Painter& painter) : painter_(painter) {}
  ~ValuePicker();
  ValuePicker(const ValuePicker&) = delete;
  ValuePicker& operator=(const ValuePicker&) = delete;

  bool Create(HWND owner, HINSTANCE instance);
  // `anchor` is the control, on the screen.
  void Show(const PickRequest& request, const RECT& anchor, UINT dpi, const Theme& theme, Put put);
  void Hide();  // keeps what was chosen
  // A key that the page gave up, with the name pages have for it.
  void OnPageKey(const std::wstring& key);
  bool visible() const { return visible_; }

 private:
  using Kind = PickRequest::Kind;
  enum class Part {
    kNone,
    kEarlier,
    kMuchEarlier,
    kLater,
    kMuchLater,
    kCell,
    kHour,
    kMinute,
    kClear,
    kNow,
    kShade,
    kHue,
  };
  struct Spot {
    Part part = Part::kNone;
    int index = 0;
    bool operator==(const Spot&) const = default;
  };
  struct Hsv {
    float hue = 0;  // from 0 to 1, as the others
    float saturation = 0;
    float value = 0;
  };

  std::vector<AccessibleItem> AccessibleItems() const;
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void OnKey(UINT key);
  void OnChar(wchar_t c);
  void Click(Spot spot);
  void SetHover(Spot spot);
  void DragColor(POINT point);
  void Change();              // what is chosen is told to the page
  void Finish(bool changed);  // told as the last
  void Read(const std::wstring& value);
  std::wstring Value() const;
  bool HasDays() const;
  bool HasTime() const;
  Day CellDay(int index) const;
  bool IsAllowed(int cell) const;
  bool IsDayAllowed(const Day& day) const;
  bool IsTimeAllowed(int minutes) const;
  Spot HitTest(POINT point) const;
  RECT HeaderRect(Part part) const;
  RECT CellRect(int index) const;
  RECT TimeRect(bool minutes) const;  // the whole column
  RECT FooterRect(Part part) const;
  RECT ShadeRect() const;
  RECT HueRect() const;
  SIZE Size() const;
  void Paint();
  void PaintDays();
  void PaintTime(bool minutes);
  void PaintColor();
  void PaintFooter();
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  HWND hwnd_ = nullptr;
  HWND owner_ = nullptr;
  PickRequest request_;
  Put put_;
  Theme theme_;
  UINT dpi_ = 96;
  bool visible_ = false;
  bool tracking_ = false;
  bool motion_ = false;
  int alpha_ = 255;
  HoverFades fades_;
  LONGLONG tick_ = 0;  // of the last step of the fades
  int first_weekday_ = 0;
  Spot hover_;
  std::unique_ptr<Accessible> accessible_;
  Spot drag_;
  Day shown_;  // a day of the month that is shown
  Day day_;    // chosen, or where the keys are
  bool has_day_ = false;
  int minutes_ = 0;
  bool has_time_ = false;
  int hour_scroll_ = 0;  // rows
  int minute_scroll_ = 0;
  bool cleared_ = false;
  bool touched_ = false;
  Hsv color_;
  std::wstring hex_;  // being written
  std::vector<uint32_t> shade_;
  std::vector<uint32_t> hue_;
};

}  // namespace sill
