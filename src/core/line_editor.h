// The text of a one-line field without any system: caret, selection, undo and composition.
// Positions are UTF-16 units (std::wstring on both systems) and never fall inside a surrogate
// pair, between a letter and its combining marks, or around a zero-width joiner.
#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>

namespace sill {

class LineEditor {
 public:
  enum class Motion { kLeft, kRight, kWordLeft, kWordRight, kHome, kEnd };

  static constexpr size_t kUndoSteps = 100;

  // The most units the text can hold.
  explicit LineEditor(size_t limit) : limit_(limit) {}

  // While composing, the composition is part of the text.
  const std::wstring& text() const { return text_; }
  size_t caret() const { return caret_; }
  size_t anchor() const { return anchor_; }
  size_t selection_start() const { return anchor_ < caret_ ? anchor_ : caret_; }
  size_t selection_end() const { return anchor_ < caret_ ? caret_ : anchor_; }
  bool HasSelection() const { return anchor_ != caret_; }
  std::wstring Selected() const;

  // Replaces everything, caret at the end, undo forgotten. Cut to the limit.
  void SetText(std::wstring_view text);

  // Replaces the selection. Control characters are dropped and a tab becomes a space, so a pasted
  // address split in lines becomes one. Cut to the limit. False when nothing changed.
  // Every bool below is also true when it only cancelled a composition (the text changed).
  bool Insert(std::wstring_view text);

  // With a selection they delete it. False when there was nothing to delete.
  bool Backspace();
  bool Delete();
  bool BackspaceWord();
  bool DeleteWord();

  void Move(Motion motion, bool extend);
  void Select(size_t anchor, size_t caret);
  void SelectAll();
  void SelectWord(size_t index);

  bool Undo();
  bool Redo();
  bool CanUndo() const { return !undo_.empty(); }
  bool CanRedo() const { return !redo_.empty(); }

  // Dead keys and IME. The composition replaces the selection and leaves undo alone; caret is an
  // offset in it. Every other edit or move cancels it first.
  void SetComposition(std::wstring_view text, size_t caret);
  // Ends it with this text: cancels, then Insert. Works without a composition too.
  bool CommitComposition(std::wstring_view text);
  void CancelComposition();
  bool composing() const { return composing_; }
  size_t composition_start() const { return comp_start_; }
  size_t composition_end() const { return comp_start_ + comp_size_; }

 private:
  struct State {
    std::wstring text;
    size_t anchor = 0;
    size_t caret = 0;
  };
  // Edits of one group in a row are a single undo step.
  enum class Group { kNone, kTyping, kBackspace, kDelete };

  State Current() const { return {text_, anchor_, caret_}; }
  void Restore(State state);
  bool Replace(size_t from, size_t to, std::wstring_view with, Group group, bool new_step);
  bool Erase(size_t from, size_t to, Group group);
  size_t WordBack(size_t from) const;
  size_t WordForward(size_t from) const;

  size_t limit_;
  std::wstring text_;
  size_t anchor_ = 0;
  size_t caret_ = 0;
  std::deque<State> undo_;  // states before each step
  std::deque<State> redo_;
  Group group_ = Group::kNone;
  bool composing_ = false;
  State before_composition_;
  size_t comp_start_ = 0;
  size_t comp_size_ = 0;
};

}  // namespace sill
