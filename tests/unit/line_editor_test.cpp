#include "core/line_editor.h"

#include <string>

#include "test.h"

using namespace sill;
using Motion = LineEditor::Motion;

namespace {

// U+1F600 as its two UTF-16 units: one wchar_t per unit also where wchar_t is 32 bits.
const std::wstring kEmoji = {static_cast<wchar_t>(0xD83D), static_cast<wchar_t>(0xDE00)};
const std::wstring kAcute = {L'e', static_cast<wchar_t>(0x0301)};  // e and a combining acute accent
const std::wstring kJoin = {static_cast<wchar_t>(0x200D)};

LineEditor Make(const std::wstring& text, size_t limit = 100) {
  LineEditor editor(limit);
  editor.SetText(text);
  return editor;
}

void Type(LineEditor& editor, const std::wstring& text) {
  for (const wchar_t c : text) editor.Insert(std::wstring(1, c));
}

}  // namespace

TEST(LineEditorSetTextPutsTheCaretAtTheEnd) {
  LineEditor editor = Make(L"abc");
  CHECK(editor.text() == L"abc");
  CHECK(editor.caret() == 3 && editor.anchor() == 3);
  CHECK(!editor.HasSelection());
  Type(editor, L"d");
  editor.SetText(L"x");
  CHECK(!editor.CanUndo() && !editor.CanRedo());
}

TEST(LineEditorInsertReplacesTheSelection) {
  LineEditor editor = Make(L"hello world");
  editor.Select(0, 5);
  CHECK(editor.Selected() == L"hello");
  CHECK(editor.Insert(L"bye"));
  CHECK(editor.text() == L"bye world");
  CHECK(editor.caret() == 3 && !editor.HasSelection());
  CHECK(!editor.Insert(L""));
}

TEST(LineEditorInsertDropsBreaksAndTurnsTabsIntoSpaces) {
  LineEditor editor = Make(L"");
  CHECK(editor.Insert(L"http://a\r\n.com/\tx\x01y\x7f"));
  CHECK(editor.text() == L"http://a.com/ xy");
  CHECK(!editor.Insert(L"\r\n\n"));
  CHECK(editor.text() == L"http://a.com/ xy");
}

TEST(LineEditorInsertIsCutAtTheLimit) {
  LineEditor editor = Make(L"abc", 5);
  CHECK(editor.Insert(L"defg"));
  CHECK(editor.text() == L"abcde");
  CHECK(!editor.Insert(L"x"));
  editor.Select(0, 2);
  CHECK(editor.Insert(L"xyz"));  // the selection makes room
  CHECK(editor.text() == L"xycde");
}

TEST(LineEditorLimitNeverCutsAPair) {
  LineEditor editor = Make(L"abc", 4);
  CHECK(!editor.Insert(kEmoji));
  CHECK(editor.text() == L"abc");
  LineEditor other = Make(L"", 3);
  other.Insert(L"a" + kEmoji + kEmoji);
  CHECK(other.text() == L"a" + kEmoji);
  LineEditor accent = Make(L"", 2);
  accent.Insert(L"a" + kAcute);  // a, e, accent: the accent stays with its letter
  CHECK(accent.text() == L"a");
  LineEditor set(2);
  set.SetText(kEmoji + kEmoji);
  CHECK(set.text() == kEmoji);
}

TEST(LineEditorBackspaceAndDeleteStepOverWholeCharacters) {
  LineEditor editor = Make(L"a" + kEmoji + kAcute);
  CHECK(editor.Backspace());
  CHECK(editor.text() == L"a" + kEmoji);
  CHECK(editor.Backspace());
  CHECK(editor.text() == L"a");
  editor.Move(Motion::kHome, false);
  CHECK(!editor.Backspace());
  CHECK(editor.Delete());
  CHECK(editor.text().empty());
  CHECK(!editor.Delete());
  LineEditor pair = Make(kEmoji + L"b");
  pair.Move(Motion::kHome, false);
  CHECK(pair.Delete());
  CHECK(pair.text() == L"b");
}

TEST(LineEditorDeletingWithASelectionDeletesIt) {
  LineEditor editor = Make(L"abcdef");
  editor.Select(1, 4);
  CHECK(editor.Backspace());
  CHECK(editor.text() == L"aef" && editor.caret() == 1);
  editor.Select(0, 2);
  CHECK(editor.Delete());
  CHECK(editor.text() == L"f");
  editor.SetText(L"one two");
  editor.Select(2, 5);
  CHECK(editor.BackspaceWord());
  CHECK(editor.text() == L"onwo");
  editor.Select(1, 2);
  CHECK(editor.DeleteWord());
  CHECK(editor.text() == L"owo");
}

TEST(LineEditorWordDeletion) {
  LineEditor editor = Make(L"foo bar_1  baz");
  CHECK(editor.BackspaceWord());
  CHECK(editor.text() == L"foo bar_1  ");
  CHECK(editor.BackspaceWord());
  CHECK(editor.text() == L"foo ");
  CHECK(editor.BackspaceWord());
  CHECK(editor.text().empty());
  CHECK(!editor.BackspaceWord());

  editor.SetText(L"foo, bar baz");
  editor.Move(Motion::kHome, false);
  CHECK(editor.DeleteWord());
  CHECK(editor.text() == L"bar baz");
  editor.Move(Motion::kEnd, false);
  CHECK(editor.DeleteWord() == false);
}

TEST(LineEditorWordsHoldAccentedLettersAndAcceptEmojiAsSeparators) {
  const std::wstring word = {
      L'c', L'a', L'f', static_cast<wchar_t>(0xE9), L' ', static_cast<wchar_t>(0xFC), L'b',
      L'e', L'r', L' '};
  LineEditor editor = Make(word + kEmoji + L" x");
  editor.Move(Motion::kHome, false);
  editor.Move(Motion::kWordRight, false);
  CHECK(editor.caret() == 5);  // past "caf", e acute and the space
  editor.Move(Motion::kWordRight, false);
  CHECK(editor.caret() == 13);  // the emoji is a separator, with the spaces around it
  editor.Move(Motion::kWordRight, false);
  CHECK(editor.caret() == editor.text().size());
  editor.Move(Motion::kWordLeft, false);
  CHECK(editor.caret() == editor.text().size() - 1);
  editor.Move(Motion::kWordLeft, false);
  CHECK(editor.caret() == 5);
}

TEST(LineEditorMovesStepOverClusters) {
  LineEditor editor = Make(L"a" + kEmoji + kAcute + kJoin + L"b");
  editor.Move(Motion::kHome, false);
  editor.Move(Motion::kRight, false);
  CHECK(editor.caret() == 1);
  editor.Move(Motion::kRight, false);
  CHECK(editor.caret() == 3);  // over the pair
  editor.Move(Motion::kRight, false);
  CHECK(editor.caret() == 7);  // e, its accent, the joiner and b hold together
  editor.Move(Motion::kRight, false);
  CHECK(editor.caret() == 7);
  editor.Move(Motion::kLeft, false);
  CHECK(editor.caret() == 3);
  editor.Move(Motion::kLeft, false);
  CHECK(editor.caret() == 1);
  editor.Move(Motion::kHome, false);
  editor.Move(Motion::kLeft, false);
  CHECK(editor.caret() == 0);
}

TEST(LineEditorMoveExtendsOrCollapsesTheSelection) {
  LineEditor editor = Make(L"hello world");
  editor.Move(Motion::kHome, false);
  editor.Move(Motion::kWordRight, true);
  CHECK(editor.anchor() == 0 && editor.caret() == 6);
  CHECK(editor.selection_start() == 0 && editor.selection_end() == 6);
  editor.Move(Motion::kEnd, true);
  CHECK(editor.Selected() == L"hello world");
  editor.Move(Motion::kLeft, false);  // to the left edge, not one step
  CHECK(editor.caret() == 0 && !editor.HasSelection());
  editor.Select(2, 5);
  editor.Move(Motion::kRight, false);
  CHECK(editor.caret() == 5 && !editor.HasSelection());
  editor.Select(5, 2);
  editor.Move(Motion::kRight, true);  // extending moves the caret end
  CHECK(editor.anchor() == 5 && editor.caret() == 3);
  editor.Move(Motion::kHome, true);
  CHECK(editor.selection_start() == 0 && editor.selection_end() == 5);
}

TEST(LineEditorSelectClampsAndLeavesPairs) {
  LineEditor editor = Make(L"a" + kEmoji + L"b");
  editor.Select(100, 200);
  CHECK(editor.anchor() == 4 && editor.caret() == 4);
  editor.Select(2, 100);  // 2 is inside the pair
  CHECK(editor.anchor() == 1 && editor.caret() == 4);
  editor.Select(0, 2);  // the end moves out, so the pair is wholly selected
  CHECK(editor.anchor() == 0 && editor.caret() == 3);
  editor.Select(3, 2);
  CHECK(editor.anchor() == 3 && editor.caret() == 1);
  editor.Select(2, 2);
  CHECK(editor.anchor() == 1 && editor.caret() == 1);
  LineEditor accent = Make(kAcute + L"x");
  accent.Select(1, 1);
  CHECK(accent.caret() == 0);
}

TEST(LineEditorSelectAll) {
  LineEditor editor = Make(L"abc" + kEmoji);
  editor.SelectAll();
  CHECK(editor.anchor() == 0 && editor.caret() == 5);
  CHECK(editor.Selected() == L"abc" + kEmoji);
}

TEST(LineEditorSelectWord) {
  LineEditor editor = Make(L"foo  bar");
  editor.SelectWord(1);
  CHECK(editor.Selected() == L"foo");
  editor.SelectWord(3);  // on the spaces: they are the run
  CHECK(editor.Selected() == L"  ");
  editor.SelectWord(100);  // past the end: the last word
  CHECK(editor.Selected() == L"bar");
  editor.SetText(L"");
  editor.SelectWord(0);
  CHECK(!editor.HasSelection());
  editor.SetText(L"ab" + kAcute + kEmoji);
  editor.SelectWord(3);  // on the accent: the letter's word
  CHECK(editor.Selected() == L"ab" + kAcute);
  editor.SelectWord(5);  // inside the pair
  CHECK(editor.Selected() == kEmoji);
}

TEST(LineEditorTypingInARowIsOneUndoStep) {
  LineEditor editor = Make(L"");
  Type(editor, L"abc");
  CHECK(editor.CanUndo() && !editor.CanRedo());
  CHECK(editor.Undo());
  CHECK(editor.text().empty());
  CHECK(!editor.CanUndo() && editor.CanRedo());
  CHECK(editor.Redo());
  CHECK(editor.text() == L"abc" && editor.caret() == 3);
  CHECK(!editor.Redo());
}

TEST(LineEditorASpaceAfterAWordStartsAStep) {
  LineEditor editor = Make(L"");
  Type(editor, L"hello world");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"hello");
  CHECK(editor.Undo());
  CHECK(editor.text().empty());
  CHECK(!editor.Undo());
  Type(editor, L"a  b");  // a second space after a space is not a break
  CHECK(editor.Undo());
  CHECK(editor.text() == L"a");
}

TEST(LineEditorMovesPastesAndDeletionsBreakTyping) {
  LineEditor editor = Make(L"");
  Type(editor, L"ab");
  editor.Move(Motion::kLeft, false);
  Type(editor, L"c");
  CHECK(editor.text() == L"acb");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"ab");
  editor.Move(Motion::kEnd, false);
  Type(editor, L"d");
  editor.Insert(L"xyz");
  Type(editor, L"e");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abdxyz");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abd");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"ab");
  CHECK(editor.Undo());
  CHECK(editor.text().empty());
}

TEST(LineEditorDeletionsOfTheSameKindAreOneStep) {
  LineEditor editor = Make(L"abcdef");
  editor.Backspace();
  editor.Backspace();
  editor.Move(Motion::kHome, false);
  editor.Delete();
  editor.Delete();
  CHECK(editor.text() == L"cd");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abcd");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abcdef");
  CHECK(!editor.Undo());

  editor.Move(Motion::kEnd, false);
  editor.Backspace();
  editor.Delete();  // nothing to delete at the end; no step
  Type(editor, L"x");
  editor.Backspace();
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abcdex");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abcde");
}

TEST(LineEditorUndoRestoresCaretAndSelection) {
  LineEditor editor = Make(L"hello world");
  editor.Select(6, 11);
  editor.Insert(L"there");
  CHECK(editor.Undo());
  CHECK(editor.text() == L"hello world");
  CHECK(editor.anchor() == 6 && editor.caret() == 11);
  CHECK(editor.Redo());
  CHECK(editor.text() == L"hello there" && editor.caret() == 11 && !editor.HasSelection());
  editor.Select(11, 0);
  editor.Backspace();
  CHECK(editor.Undo());
  CHECK(editor.anchor() == 11 && editor.caret() == 0);
}

TEST(LineEditorAnEditClearsRedo) {
  LineEditor editor = Make(L"");
  Type(editor, L"ab");
  editor.Undo();
  CHECK(editor.CanRedo());
  Type(editor, L"c");
  CHECK(!editor.CanRedo());
  CHECK(editor.text() == L"c");
}

TEST(LineEditorUndoIsBounded) {
  LineEditor editor = Make(L"", 1000);
  for (int i = 0; i < 150; ++i) {
    editor.Insert(L"ab");  // a paste each time: one step each
  }
  int steps = 0;
  while (editor.Undo()) ++steps;
  CHECK(steps == static_cast<int>(LineEditor::kUndoSteps));
  CHECK(editor.text().size() == 100);  // the oldest 50 pastes stayed
}

TEST(LineEditorCompositionShowsInPlaceOfTheSelection) {
  LineEditor editor = Make(L"abcd");
  editor.Select(1, 3);
  editor.SetComposition(L"XY", 1);
  CHECK(editor.composing());
  CHECK(editor.text() == L"aXYd");
  CHECK(editor.composition_start() == 1 && editor.composition_end() == 3);
  CHECK(editor.caret() == 2 && !editor.HasSelection());
  editor.SetComposition(L"XYZ", 3);
  CHECK(editor.text() == L"aXYZd" && editor.composition_end() == 4 && editor.caret() == 4);
  CHECK(!editor.CanUndo());
}

TEST(LineEditorCompositionCancelledRestoresTheSelection) {
  LineEditor editor = Make(L"abcd");
  editor.Select(1, 3);
  editor.SetComposition(L"XY", 2);
  editor.CancelComposition();
  CHECK(!editor.composing());
  CHECK(editor.text() == L"abcd");
  CHECK(editor.anchor() == 1 && editor.caret() == 3);
  CHECK(!editor.CanUndo());
  editor.CancelComposition();  // nothing to cancel
  CHECK(editor.text() == L"abcd");
}

TEST(LineEditorCompositionCommittedIsOneUndoStep) {
  LineEditor editor = Make(L"abcd");
  editor.Select(1, 3);
  const std::wstring kana = {static_cast<wchar_t>(0x3042), static_cast<wchar_t>(0x3044)};
  editor.SetComposition(kana.substr(0, 1), 1);
  CHECK(editor.CommitComposition(kana));
  CHECK(!editor.composing());
  CHECK(editor.text() == L"a" + kana + L"d" && editor.caret() == 3);
  CHECK(editor.Undo());
  CHECK(editor.text() == L"abcd");
  CHECK(editor.anchor() == 1 && editor.caret() == 3);
  CHECK(!editor.CanUndo());
  CHECK(editor.CommitComposition(L"Z"));  // without a composition it is an insert
  CHECK(editor.text() == L"aZd");
}

TEST(LineEditorOtherEditsCancelTheComposition) {
  LineEditor editor = Make(L"ab");
  editor.SetComposition(L"X", 1);
  editor.Move(Motion::kLeft, false);
  CHECK(!editor.composing() && editor.text() == L"ab" && editor.caret() == 1);

  editor.SetComposition(L"X", 1);
  editor.Insert(L"c");
  CHECK(!editor.composing() && editor.text() == L"acb");

  editor.SetComposition(L"X", 1);
  CHECK(editor.Backspace());
  CHECK(editor.text() == L"ab");

  editor.SetComposition(L"X", 1);
  editor.SetText(L"new");
  CHECK(!editor.composing() && editor.text() == L"new");

  editor.SetComposition(L"X", 1);
  editor.Select(0, 1);
  CHECK(!editor.composing() && editor.text() == L"new");
}

TEST(LineEditorCompositionRespectsTheLimitAndPairs) {
  LineEditor editor = Make(L"ab", 4);
  editor.SetComposition(L"x" + kEmoji, 3);
  CHECK(editor.text() == L"abx");
  CHECK(editor.composition_end() == 3);
  editor.SetComposition(kEmoji, 1);  // the caret cannot be inside the pair
  CHECK(editor.text() == L"ab" + kEmoji && editor.caret() == 2);
  editor.SetComposition(L"x\r\ny", 100);
  CHECK(editor.text() == L"abxy" && editor.caret() == 4);
}

TEST(LineEditorCaretNeverStaysInsideAClusterAfterAnEdit) {
  const wchar_t kMark = 0x0301;
  const wchar_t kJoiner = 0x200D;
  LineEditor mark = Make(std::wstring{kMark, L'b'});
  mark.Move(Motion::kHome, false);
  mark.Insert(L"a");
  size_t c = mark.caret();
  mark.Select(c, c);
  CHECK(mark.caret() == c);

  LineEditor join = Make(L"ab");
  join.Move(Motion::kHome, false);
  join.Move(Motion::kRight, false);
  join.Insert(std::wstring(1, kJoiner));
  c = join.caret();
  join.Select(c, c);
  CHECK(join.caret() == c);

  LineEditor pair =
      Make(std::wstring{static_cast<wchar_t>(0xD83D), L'x', static_cast<wchar_t>(0xDE00)});
  pair.Move(Motion::kHome, false);
  pair.Move(Motion::kRight, false);
  pair.Delete();
  CHECK(pair.text().size() == 2);
  c = pair.caret();
  pair.Select(c, c);
  CHECK(pair.caret() == c);
}

TEST(LineEditorArgumentMayBeAViewIntoTheText) {
  LineEditor editor = Make(L"ab");
  editor.SetComposition(L"X", 1);
  const std::wstring_view view(editor.text().data() + editor.composition_start(), 1);
  CHECK(editor.CommitComposition(view));
  CHECK(editor.text() == L"abX");

  LineEditor longer = Make(L"ab", 1000);
  const std::wstring composed(200, L'q');
  longer.SetComposition(composed, 200);
  longer.CommitComposition(
      std::wstring_view(longer.text()).substr(longer.composition_start(), 150));
  CHECK(longer.text() == L"ab" + std::wstring(150, L'q'));

  LineEditor set = Make(L"ab");
  set.SetComposition(std::wstring(100, L'z'), 100);
  set.SetText(std::wstring_view(set.text()).substr(1, 50));
  CHECK(set.text() == L"b" + std::wstring(49, L'z'));
  LineEditor again = Make(L"ab");
  again.SetComposition(std::wstring(100, L'z'), 100);
  again.SetComposition(std::wstring_view(again.text()).substr(1, 40), 40);
  CHECK(again.text() == L"abb" + std::wstring(39, L'z'));
}

TEST(LineEditorCancellingACompositionCountsAsAChange) {
  LineEditor editor = Make(L"ab");
  editor.Move(Motion::kHome, false);
  editor.SetComposition(L"X", 1);
  CHECK(editor.Backspace());
  CHECK(editor.text() == L"ab" && !editor.CanUndo());
  editor.SetComposition(L"X", 1);
  CHECK(editor.CommitComposition(L""));
  CHECK(editor.text() == L"ab" && !editor.CanUndo());
  editor.SetComposition(L"X", 1);
  CHECK(editor.Undo());
  CHECK(editor.text() == L"ab");
  editor.SetComposition(L"X", 1);
  CHECK(editor.Redo());
  editor.SetComposition(L"X", 1);
  CHECK(editor.Insert(L""));
  editor.SetComposition(L"X", 1);
  CHECK(editor.Delete() == true && editor.text() == L"b");
}

TEST(LineEditorCompositionCaretStaysAfterItsLetter) {
  LineEditor editor = Make(std::wstring{static_cast<wchar_t>(0x0301), L'b'});
  editor.Move(Motion::kHome, false);
  editor.SetComposition(L"a", 1);
  CHECK(editor.caret() > 0);
}

TEST(LineEditorEmptyCompositionWithoutOneDoesNothing) {
  LineEditor editor = Make(L"abc");
  editor.SelectAll();
  editor.SetComposition(L"", 0);
  CHECK(!editor.composing());
  CHECK(editor.HasSelection() && editor.text() == L"abc");
  editor.SetComposition(L"\r", 0);
  CHECK(!editor.composing() && editor.HasSelection());
}

TEST(LineEditorUndoAndRedoGoThroughSeveralSteps) {
  LineEditor editor = Make(L"");
  editor.Insert(L"one");
  editor.Insert(L"two");
  editor.Insert(L"three");
  CHECK(editor.Undo() && editor.Undo());
  CHECK(editor.text() == L"one");
  CHECK(editor.Redo());
  CHECK(editor.text() == L"onetwo");
  CHECK(editor.Redo());
  CHECK(editor.text() == L"onetwothree");
  CHECK(!editor.Redo());
  CHECK(editor.Undo() && editor.Undo() && editor.Undo());
  CHECK(editor.text().empty() && !editor.Undo());
  CHECK(editor.Redo() && editor.Redo() && editor.Redo());
  CHECK(editor.text() == L"onetwothree" && editor.caret() == 11);
}

TEST(LineEditorMoreEditsAndQueriesCancelTheComposition) {
  LineEditor editor = Make(L"ab cd");
  editor.Move(Motion::kHome, false);
  editor.SetComposition(L"X", 1);
  CHECK(editor.Delete());
  CHECK(!editor.composing() && editor.text() == L"b cd");

  editor.SetComposition(L"X", 1);
  editor.Move(Motion::kEnd, false);
  CHECK(!editor.composing() && editor.text() == L"b cd");
  editor.SetComposition(L"X", 1);
  CHECK(editor.BackspaceWord());
  CHECK(editor.text() == L"b ");
  editor.SetComposition(L"X", 1);
  editor.Move(Motion::kHome, false);
  editor.SetComposition(L"X", 1);
  CHECK(editor.DeleteWord());
  CHECK(editor.text() == L"");
  editor.SetText(L"ab cd");
  editor.SetComposition(L"X", 1);
  editor.SelectWord(3);
  CHECK(!editor.composing() && editor.Selected() == L"cd");
}

TEST(LineEditorCommitHitsTheLimit) {
  LineEditor editor = Make(L"abcd", 5);
  editor.Move(Motion::kHome, false);
  editor.SetComposition(L"XY", 2);
  CHECK(editor.CommitComposition(L"XYZ"));
  CHECK(editor.text() == L"Xabcd");
  CHECK(editor.CanUndo());
  editor.SetComposition(L"Q", 1);
  CHECK(editor.CommitComposition(L"Q"));  // the composition was undone; nothing is left to insert
  CHECK(editor.text() == L"Xabcd");
}
