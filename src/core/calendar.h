// Days, and how the controls of pages write them.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sill {

struct Day {
  int year = 0;
  int month = 0;  // from 1
  int day = 0;    // from 1
  auto operator<=>(const Day&) const = default;
};

int DaysIn(int year, int month);
int Weekday(const Day& day);  // 0 for Monday
Day AddDays(const Day& day, int days);
Day AddMonths(const Day& day, int months);  // the last of the month when it has no such day

struct Week {
  int year = 0;
  int week = 0;
};
Week IsoWeek(const Day& day);
Day MondayOf(const Week& week);

// "2026-12-01"
std::wstring DayText(const Day& day);
std::optional<Day> ParseDay(std::wstring_view text);
// "2026-12"
std::wstring MonthText(const Day& day);
std::optional<Day> ParseMonth(std::wstring_view text);  // its first day
// "2026-W49"
std::wstring WeekText(const Week& week);
std::optional<Week> ParseWeek(std::wstring_view text);
// "09:30", from minutes
std::wstring TimeOfDayText(int minutes);
std::optional<int> ParseTimeOfDay(std::wstring_view text);

}  // namespace sill
