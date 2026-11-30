// A page that Sill draws: a title, perhaps a search, and a list of rows. It knows how to show them
// and what was clicked, not what they mean.
#pragma once

#include <windows.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "ui/icon_cache.h"
#include "ui/painter.h"
#include "ui/theme.h"

namespace sill {

struct PanelButton {
  int action = 0;
  std::wstring text;
  bool on = false;  // the one that is chosen, in a row of choices
};

// A category, at the left of the page.
struct PanelNav {
  int action = 0;
  std::wstring glyph;
  std::wstring text;
  bool on = false;
  bool apart = false;  // from the one before
};

struct PanelRow {
  enum class Kind { kSection, kItem, kNote };

  Kind kind = Kind::kItem;
  int action = 0;  // of the row itself, 0 when it has none
  int remove = 0;  // what Delete does, 0 for nothing
  std::wstring text;
  std::wstring detail;    // after the text, or under it in a card; quieter
  std::wstring glyph;     // before the text
  bool card = false;      // rows in a row share a frame
  bool choices = false;   // the buttons are, and one is on
  std::wstring icon_url;  // of the site whose icon stands before the text
  bool has_switch = false;
  bool on = false;
  float progress = -1;               // from 0 to 1, drawn under the row; negative for none
  std::vector<PanelButton> buttons;  // at the right
};

struct PanelPage {
  std::wstring title;
  std::wstring glyph;
  std::wstring search;     // what stands in the empty search, or nothing for no search
  std::wstring nav_title;  // over the categories
  std::vector<PanelNav> nav;
  std::vector<PanelRow> rows;
};

class Panel {
 public:
  static constexpr size_t kNoRow = static_cast<size_t>(-1);  // of the action of a category

  struct Callbacks {
    std::function<void(size_t row, int action)> on_action;
    std::function<void(const std::wstring& query)> on_query;
    std::function<void()> on_changed;  // to be drawn again
  };

  Panel(Painter& painter, IconCache& icons) : painter_(painter), icons_(icons) {}
  void SetCallbacks(Callbacks callbacks) { callbacks_ = std::move(callbacks); }

  // With `fresh`, as a page that was not there before: from the top, with nothing typed.
  void Set(PanelPage page, bool fresh);
  void Clear();  // lets go of the rows

  void SetLayout(const RECT& area, UINT dpi);
  void Paint(Painter& painter, const Theme& theme) const;

  void OnMouseMove(POINT point);
  void OnMouseLeave();
  bool OnClick(POINT point);  // true when it was on something
  bool OnWheel(int delta);
  bool OnKey(UINT key);
  bool OnChar(wchar_t c);

  bool Contains(POINT point) const { return PtInRect(&area_, point) != FALSE; }
  bool IsOverButton(POINT point) const { return HitTest(point).action != 0; }

 private:
  struct Hit {
    size_t row = kNone;
    int action = 0;
    size_t button = kNone;  // of the row, or kNone for the row itself
    size_t nav = kNone;
    bool operator==(const Hit&) const = default;
  };
  static constexpr size_t kNone = static_cast<size_t>(-1);

  int HeightOf(size_t row) const;
  int NavWidth() const;
  bool IsNavNarrow() const;
  int ContentWidth() const;
  RECT NavRect(size_t index) const;
  RECT SearchRect() const;
  int TextLeft(size_t row) const;
  void PaintNav(Painter& painter, const Theme& theme) const;
  void PaintSearch(Painter& painter, const Theme& theme) const;
  void PaintButtons(Painter& painter, const Theme& theme, size_t index) const;
  void PaintSwitch(Painter& painter, const Theme& theme, const RECT& track, bool on) const;
  void Measure();
  int ViewTop() const;
  int MaxScroll() const;
  RECT RowRect(size_t index) const;
  RECT ButtonRect(size_t row, size_t button) const;
  size_t RowAt(int y) const;  // the first row that ends below
  Hit HitTest(POINT point) const;
  void Select(size_t row);
  void MoveSelection(int step);
  void MoveButton(int step);
  void Activate();
  bool IsSelectable(size_t row) const;
  void SetScroll(int scroll);
  void Changed() const;
  void SetQuery(std::wstring query);
  void PaintRow(Painter& painter, const Theme& theme, size_t index) const;
  int S(int size) const { return Scale(size, dpi_); }

  Painter& painter_;
  IconCache& icons_;
  Callbacks callbacks_;
  std::wstring title_;
  std::wstring glyph_;
  std::wstring search_;
  std::wstring nav_title_;
  std::vector<PanelNav> nav_;
  std::wstring query_;
  std::vector<PanelRow> rows_;
  std::vector<int> tops_;                  // one more than rows
  std::vector<std::vector<int>> widths_;   // of the buttons
  std::vector<int> below_;                 // how many lines of buttons stand under the text
  std::vector<std::vector<POINT>> spots_;  // of those buttons: where in the line, and which
  std::map<std::wstring, int> text_widths_;
  RECT area_{};
  UINT dpi_ = 96;
  int scroll_ = 0;
  Hit hover_;
  size_t selected_ = kNone;
  size_t selected_button_ = kNone;  // of that row, or kNone for the row itself
};

}  // namespace sill
