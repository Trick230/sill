#include "core/calendar.h"

#include <algorithm>
#include <cwchar>

namespace sill {
namespace {

// Days since 1970, as the civil calendar goes.
long long Number(const Day& day) {
  const long long year = day.month <= 2 ? day.year - 1 : day.year;
  const long long era = (year >= 0 ? year : year - 399) / 400;
  const long long of_era = year - era * 400;
  const long long of_year = (153LL * (day.month + (day.month > 2 ? -3 : 9)) + 2) / 5 + day.day - 1;
  return era * 146'097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719'468;
}

Day FromNumber(long long number) {
  number += 719'468;
  const long long era = (number >= 0 ? number : number - 146'096) / 146'097;
  const long long of_era = number - era * 146'097;
  const long long year = (of_era - of_era / 1'460 + of_era / 36'524 - of_era / 146'096) / 365;
  const long long of_year = of_era - (365 * year + year / 4 - year / 100);
  const long long shifted = (5 * of_year + 2) / 153;
  Day day;
  day.day = static_cast<int>(of_year - (153 * shifted + 2) / 5 + 1);
  day.month = static_cast<int>(shifted < 10 ? shifted + 3 : shifted - 9);
  day.year = static_cast<int>(year + era * 400 + (day.month <= 2 ? 1 : 0));
  return day;
}

std::wstring Padded(int value, size_t width) {
  std::wstring text = std::to_wstring(value);
  if (text.size() < width) text.insert(0, width - text.size(), L'0');
  return text;
}

// The digits before `end`, which is taken too.
std::optional<int> Take(std::wstring_view& text, std::wstring_view end) {
  int value = 0;
  size_t count = 0;
  while (count < text.size() && count < 6 && text[count] >= L'0' && text[count] <= L'9') {
    value = value * 10 + (text[count++] - L'0');
  }
  if (count == 0 || !text.substr(count).starts_with(end)) return std::nullopt;
  text.remove_prefix(count + end.size());
  return value;
}

bool IsYear(int year) { return year >= 1 && year <= 9'999; }

}  // namespace

int DaysIn(int year, int month) {
  constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return month == 2 && leap ? 29 : kDays[std::clamp(month, 1, 12) - 1];
}

int Weekday(const Day& day) {
  const long long number = Number(day) + 3;  // 1970 started on a Thursday
  return static_cast<int>(((number % 7) + 7) % 7);
}

Day AddDays(const Day& day, int days) { return FromNumber(Number(day) + days); }

Day AddMonths(const Day& day, int months) {
  const int total = day.year * 12 + day.month - 1 + months;
  Day out{total / 12, total % 12 + 1, day.day};
  out.day = std::min(out.day, DaysIn(out.year, out.month));
  return out;
}

Week IsoWeek(const Day& day) {
  const Day thursday = AddDays(day, 3 - Weekday(day));
  const long long first = Number({thursday.year, 1, 1});
  return {thursday.year, static_cast<int>((Number(thursday) - first) / 7) + 1};
}

Day MondayOf(const Week& week) {
  const Day fourth{week.year, 1, 4};  // always in the first week
  return AddDays(fourth, (week.week - 1) * 7 - Weekday(fourth));
}

std::wstring DayText(const Day& day) { return MonthText(day) + L'-' + Padded(day.day, 2); }

std::optional<Day> ParseDay(std::wstring_view text) {
  const auto year = Take(text, L"-");
  const auto month = year ? Take(text, L"-") : std::nullopt;
  const auto day = month ? Take(text, L"") : std::nullopt;
  if (!day || !text.empty() || !IsYear(*year) || *month < 1 || *month > 12 || *day < 1 ||
      *day > DaysIn(*year, *month)) {
    return std::nullopt;
  }
  return Day{*year, *month, *day};
}

std::wstring MonthText(const Day& day) { return Padded(day.year, 4) + L'-' + Padded(day.month, 2); }

std::optional<Day> ParseMonth(std::wstring_view text) {
  return ParseDay(std::wstring(text) + L"-01");
}

std::wstring WeekText(const Week& week) {
  return Padded(week.year, 4) + L"-W" + Padded(week.week, 2);
}

std::optional<Week> ParseWeek(std::wstring_view text) {
  const auto year = Take(text, L"-W");
  const auto week = year ? Take(text, L"") : std::nullopt;
  if (!week || !text.empty() || !IsYear(*year) || *week < 1 || *week > 53) return std::nullopt;
  return Week{*year, *week};
}

std::wstring TimeOfDayText(int minutes) {
  return Padded(minutes / 60, 2) + L':' + Padded(minutes % 60, 2);
}

std::optional<int> ParseTimeOfDay(std::wstring_view text) {
  const auto hour = Take(text, L":");
  const auto minute = hour ? Take(text, L"") : std::nullopt;  // seconds may come after
  if (!minute || *hour > 23 || *minute > 59) return std::nullopt;
  return *hour * 60 + *minute;
}

}  // namespace sill
