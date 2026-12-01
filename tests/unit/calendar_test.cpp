#include "core/calendar.h"

#include "test.h"

using namespace sill;

TEST(CalendarKnowsDays) {
  CHECK(DaysIn(2024, 2) == 29);
  CHECK(DaysIn(2100, 2) == 28);
  CHECK(Weekday({2026, 12, 1}) == 1);
  CHECK(Weekday({1970, 1, 1}) == 3);
  CHECK((AddDays({2026, 12, 31}, 1) == Day{2027, 1, 1}));
  CHECK((AddDays({2024, 3, 1}, -1) == Day{2024, 2, 29}));
  CHECK((AddMonths({2026, 1, 31}, 1) == Day{2026, 2, 28}));
  CHECK((AddMonths({2026, 1, 5}, -1) == Day{2025, 12, 5}));
}

TEST(CalendarKnowsWeeks) {
  const Week week = IsoWeek({2027, 1, 1});
  CHECK(week.year == 2026);
  CHECK(week.week == 53);
  CHECK((MondayOf({2026, 53}) == Day{2026, 12, 28}));
  CHECK(WeekText({2026, 5}) == L"2026-W05");
}

TEST(CalendarReadsWhatPagesWrite) {
  CHECK((ParseDay(L"2026-12-01") == Day{2026, 12, 1}));
  CHECK(!ParseDay(L"2026-02-30"));
  CHECK(!ParseDay(L"2026-12-01x"));
  CHECK(!ParseDay(L""));
  CHECK((ParseMonth(L"2026-07") == Day{2026, 7, 1}));
  CHECK(ParseWeek(L"2026-W49")->week == 49);
  CHECK(!ParseWeek(L"2026-W60"));
  CHECK(ParseTimeOfDay(L"09:30:15") == 570);
  CHECK(!ParseTimeOfDay(L"25:00"));
  CHECK(TimeOfDayText(570) == L"09:30");
}
