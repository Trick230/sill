// What a control of a page offers to choose from, as the script in the page describes it.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct PickOption {
  int index = -1;  // among those of the control; negative for the name of a group
  std::wstring text;
  bool enabled = true;
};

struct PickRequest {
  enum class Kind {
    kList,
    kDate,
    kMonth,
    kWeek,
    kTime,
    kDateTime,
    kColor,
    kLogin,
    kAddress,  // these two as a sign-in: the value is the origin
    kCard
  };

  Kind kind = Kind::kList;
  int turn = 0;  // to be given back with what is chosen
  // Of the control, in pixels of the window of the page.
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  std::vector<PickOption> options;  // of a list
  int selected = -1;
  std::wstring value;  // of the others, as the control has it; of a sign-in, the origin
  // Of a sign-in: "new" where a password is made.
  std::wstring min;
  std::wstring max;
};

// The lines that the script sends. Nothing when they are not a request.
std::optional<PickRequest> ParsePick(std::wstring_view lines);

}  // namespace sill
