// The rows under the field while the user types.
#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "core/suggestions.h"
#include "ui/hover_fades.h"
#include "ui/icon_cache.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

class SuggestionList {
 public:
  static constexpr size_t kMaxRows = 6;

  explicit SuggestionList(IconCache& icons) : icons_(icons) {}

  void Set(std::vector<Suggestion> items);
  void Clear() { Set({}); }

  // Under `field`, and above `bottom`.
  void SetLayout(const RECT& field, int bottom, UINT dpi, bool in_column);
  void Paint(Painter& painter, const Theme& theme) const;

  bool visible() const { return !items_.empty() && RowCount() > 0; }
  bool Contains(POINT point) const;
  bool OnMouseMove(POINT point, bool motion);  // true when a repaint is needed
  bool Step(float seconds) { return fades_.Step(seconds); }
  RECT Box() const;
  bool Move(int step);  // past either end nothing is selected

  // The address under the point, or of the selected row.
  std::optional<std::wstring> At(POINT point) const;
  std::optional<std::wstring> Selected() const;
  // Of the selected row, as a screen reader says it: its title and address. Empty for none.
  std::wstring SelectedSaid() const;
  size_t count() const { return visible() ? RowCount() : 0; }

 private:
  static constexpr size_t kNone = static_cast<size_t>(-1);

  size_t RowCount() const;
  RECT RowRect(size_t index) const;
  size_t RowAt(POINT point) const;
  int S(int size) const { return Scale(size, dpi_); }

  IconCache& icons_;
  std::vector<Suggestion> items_;
  RECT field_{};
  int bottom_ = 0;
  UINT dpi_ = 96;
  bool in_column_ = false;
  HoverFades fades_;
  size_t hover_ = kNone;
  size_t selected_ = kNone;
};

}  // namespace sill
