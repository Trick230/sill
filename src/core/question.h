// Something a page wants to know from the user, and what was answered.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sill {

struct QuestionField {
  std::wstring label;  // what stands in it while it is empty
  std::wstring text;
  bool secret = false;
  std::vector<std::wstring> options{};  // that a list beside it offers, with one for nothing
};

struct Question {
  std::wstring title;
  std::wstring text;
  std::vector<QuestionField> fields;
  std::vector<std::wstring> choices;  // of which one is chosen, the first at the start
  std::wstring check;                 // beside a box, or nothing for no box
  std::vector<std::wstring> buttons;  // the first is the main one, the last takes it back
  bool urgent = true;                 // the page waits for it, so it takes the focus
  bool loading = false;               // the page only comes after it
  bool stays = false;                 // also when another page comes
  bool leaving = false;               // of a page that does not want to be left
};

struct Answer {
  size_t button = 0;
  std::vector<std::wstring> fields;
  size_t choice = 0;
  bool checked = false;
};

// Called once. With nothing when it went without being answered.
using QuestionDone = std::function<void(std::optional<Answer>)>;

}  // namespace sill
