#include "core/line_editor.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace sill {
namespace {

uint32_t Unit(wchar_t c) { return static_cast<uint32_t>(c); }

bool IsHigh(wchar_t c) { return Unit(c) >= 0xD800 && Unit(c) <= 0xDBFF; }
bool IsLow(wchar_t c) { return Unit(c) >= 0xDC00 && Unit(c) <= 0xDFFF; }

bool IsCombining(wchar_t c) {
  const uint32_t u = Unit(c);
  return (u >= 0x0300 && u <= 0x036F) || (u >= 0x1AB0 && u <= 0x1AFF) ||
         (u >= 0x1DC0 && u <= 0x1DFF) || (u >= 0x20D0 && u <= 0x20FF) ||
         (u >= 0xFE00 && u <= 0xFE0F) || (u >= 0xFE20 && u <= 0xFE2F);
}

constexpr wchar_t kJoiner = 0x200D;

bool IsBoundary(std::wstring_view t, size_t i) {
  if (i == 0 || i >= t.size()) return true;
  if (IsHigh(t[i - 1]) && IsLow(t[i])) return false;
  if (IsCombining(t[i])) return false;
  return t[i] != kJoiner && t[i - 1] != kJoiner;
}

size_t SnapDown(std::wstring_view t, size_t i) {
  i = std::min(i, t.size());
  while (i > 0 && !IsBoundary(t, i)) --i;
  return i;
}

size_t SnapUp(std::wstring_view t, size_t i) {
  i = std::min(i, t.size());
  while (i < t.size() && !IsBoundary(t, i)) ++i;
  return i;
}

size_t Prev(std::wstring_view t, size_t i) { return i == 0 ? 0 : SnapDown(t, i - 1); }
size_t Next(std::wstring_view t, size_t i) { return i >= t.size() ? t.size() : SnapUp(t, i + 1); }

// Letters, digits and underscore as in the Windows field, with the same answer on every system:
// outside ASCII, everything is a letter except punctuation, symbols and private use.
bool IsWordUnit(wchar_t c) {
  const uint32_t u = Unit(c);
  if (u < 0x80)
    return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_';
  if (u <= 0xBF) return u == 0xAA || u == 0xB5 || u == 0xBA;
  if (u == 0xD7 || u == 0xF7) return false;
  if (u >= 0x2000 && u <= 0x206F) return false;
  if (u >= 0x2190 && u <= 0x2BFF) return false;
  if (u >= 0x3000 && u <= 0x303F) return false;
  return u < 0xD800 || u > 0xF8FF;
}

// Whole characters only: the cut never splits a cluster.
size_t CutAt(std::wstring_view s, size_t n) {
  n = std::min(n, s.size());
  while (n > 0 && !IsBoundary(s, n)) --n;
  return n;
}

std::wstring Clean(std::wstring_view text) {
  std::wstring out;
  out.reserve(text.size());
  for (const wchar_t c : text) {
    const uint32_t u = Unit(c);
    if (c == L'\t') {
      out.push_back(L' ');
    } else if (u < 0x20 || (u >= 0x7F && u <= 0x9F) || u == 0x2028 || u == 0x2029) {
      continue;
    } else {
      out.push_back(c);
    }
  }
  return out;
}

}  // namespace

std::wstring LineEditor::Selected() const {
  return text_.substr(selection_start(), selection_end() - selection_start());
}

void LineEditor::Restore(State state) {
  text_ = std::move(state.text);
  anchor_ = state.anchor;
  caret_ = state.caret;
}

void LineEditor::SetText(std::wstring_view text) {
  std::wstring cut(text.substr(0, CutAt(text, limit_)));  // text may view our own text
  CancelComposition();
  text_ = std::move(cut);
  anchor_ = caret_ = text_.size();
  undo_.clear();
  redo_.clear();
  group_ = Group::kNone;
}

bool LineEditor::Replace(size_t from, size_t to, std::wstring_view with, Group group,
                         bool new_step) {
  if (new_step || group == Group::kNone || group != group_) {
    undo_.push_back(Current());
    if (undo_.size() > kUndoSteps) undo_.pop_front();
    redo_.clear();
  }
  text_.replace(from, to - from, with);
  anchor_ = caret_ = SnapUp(text_, from + with.size());
  group_ = group;
  return true;
}

bool LineEditor::Erase(size_t from, size_t to, Group group) {
  if (from == to) return false;
  return Replace(from, to, L"", group, false);
}

bool LineEditor::Insert(std::wstring_view text) {
  std::wstring with = Clean(text);  // before cancelling: text may view our own text
  const bool cancelled = composing_;
  CancelComposition();
  const size_t room = limit_ - (text_.size() - (selection_end() - selection_start()));
  with.resize(CutAt(with, room));
  if (with.empty()) return cancelled;
  const bool single = with.size() == 1 || (with.size() == 2 && IsHigh(with[0]) && IsLow(with[1]));
  bool new_step = HasSelection();
  // A space after a word closes the step of the word.
  if (single && with[0] == L' ' && caret_ > 0 && IsWordUnit(text_[Prev(text_, caret_)])) {
    new_step = true;
  }
  return Replace(selection_start(), selection_end(), with, single ? Group::kTyping : Group::kNone,
                 new_step);
}

bool LineEditor::Backspace() {
  const bool was = composing_;
  CancelComposition();
  if (HasSelection()) return Erase(selection_start(), selection_end(), Group::kNone) || was;
  return Erase(Prev(text_, caret_), caret_, Group::kBackspace) || was;
}

bool LineEditor::Delete() {
  const bool was = composing_;
  CancelComposition();
  if (HasSelection()) return Erase(selection_start(), selection_end(), Group::kNone) || was;
  return Erase(caret_, Next(text_, caret_), Group::kDelete) || was;
}

bool LineEditor::BackspaceWord() {
  const bool was = composing_;
  CancelComposition();
  if (HasSelection()) return Erase(selection_start(), selection_end(), Group::kNone) || was;
  return Erase(WordBack(caret_), caret_, Group::kNone) || was;
}

bool LineEditor::DeleteWord() {
  const bool was = composing_;
  CancelComposition();
  if (HasSelection()) return Erase(selection_start(), selection_end(), Group::kNone) || was;
  return Erase(caret_, WordForward(caret_), Group::kNone) || was;
}

// Back over separators, then over the word before them.
size_t LineEditor::WordBack(size_t from) const {
  while (from > 0 && !IsWordUnit(text_[Prev(text_, from)])) from = Prev(text_, from);
  while (from > 0 && IsWordUnit(text_[Prev(text_, from)])) from = Prev(text_, from);
  return from;
}

// Over the word, then over the separators after it: to the start of the next word.
size_t LineEditor::WordForward(size_t from) const {
  while (from < text_.size() && IsWordUnit(text_[from])) from = Next(text_, from);
  while (from < text_.size() && !IsWordUnit(text_[from])) from = Next(text_, from);
  return from;
}

void LineEditor::Move(Motion motion, bool extend) {
  CancelComposition();
  group_ = Group::kNone;
  if (!extend && HasSelection() && (motion == Motion::kLeft || motion == Motion::kRight)) {
    anchor_ = caret_ = motion == Motion::kLeft ? selection_start() : selection_end();
    return;
  }
  size_t to = caret_;
  switch (motion) {
    case Motion::kLeft:
      to = Prev(text_, caret_);
      break;
    case Motion::kRight:
      to = Next(text_, caret_);
      break;
    case Motion::kWordLeft:
      to = WordBack(caret_);
      break;
    case Motion::kWordRight:
      to = WordForward(caret_);
      break;
    case Motion::kHome:
      to = 0;
      break;
    case Motion::kEnd:
      to = text_.size();
      break;
  }
  caret_ = to;
  if (!extend) anchor_ = to;
}

void LineEditor::Select(size_t anchor, size_t caret) {
  CancelComposition();
  group_ = Group::kNone;
  if (anchor == caret) {
    anchor_ = caret_ = SnapDown(text_, caret);
  } else if (anchor < caret) {
    anchor_ = SnapDown(text_, anchor);
    caret_ = SnapUp(text_, caret);
  } else {
    caret_ = SnapDown(text_, caret);
    anchor_ = SnapUp(text_, anchor);
  }
}

void LineEditor::SelectAll() { Select(0, text_.size()); }

void LineEditor::SelectWord(size_t index) {
  CancelComposition();
  if (text_.empty()) return;
  size_t first = SnapDown(text_, std::min(index, text_.size() - 1));
  size_t last = first;
  const bool word = IsWordUnit(text_[first]);
  while (first > 0 && IsWordUnit(text_[Prev(text_, first)]) == word) first = Prev(text_, first);
  while (last < text_.size() && IsWordUnit(text_[last]) == word) last = Next(text_, last);
  Select(first, last);
}

bool LineEditor::Undo() {
  const bool was = composing_;
  CancelComposition();
  if (undo_.empty()) return was;
  redo_.push_back(Current());
  Restore(std::move(undo_.back()));
  undo_.pop_back();
  group_ = Group::kNone;
  return true;
}

bool LineEditor::Redo() {
  const bool was = composing_;
  CancelComposition();
  if (redo_.empty()) return was;
  undo_.push_back(Current());
  Restore(std::move(redo_.back()));
  redo_.pop_back();
  group_ = Group::kNone;
  return true;
}

void LineEditor::SetComposition(std::wstring_view text, size_t caret) {
  std::wstring with = Clean(text);  // before touching text_: text may view it
  if (!composing_) {
    if (with.empty()) return;
    before_composition_ = Current();
    comp_start_ = selection_start();
    comp_size_ = 0;
    text_.erase(comp_start_, selection_end() - comp_start_);
    composing_ = true;
  }
  const size_t room = limit_ - (text_.size() - comp_size_);
  with.resize(CutAt(with, room));
  text_.replace(comp_start_, comp_size_, with);
  comp_size_ = with.size();
  caret_ = SnapUp(text_, comp_start_ + SnapDown(with, caret));
  anchor_ = caret_;
}

void LineEditor::CancelComposition() {
  if (!composing_) return;
  composing_ = false;
  comp_size_ = 0;
  Restore(std::move(before_composition_));
  before_composition_ = State();
}

bool LineEditor::CommitComposition(std::wstring_view text) { return Insert(text); }

}  // namespace sill
