// The pages that were visited. The file is only added to while pages load, and is read when it is
// needed: nothing of it stays in memory.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

struct Visit {
  int64_t time = 0;  // seconds since 1970, UTC
  std::wstring url;
  std::wstring title;

  bool operator==(const Visit&) const = default;
};

// Only pages that the web has an address for are kept.
bool IsWorthKeeping(std::wstring_view url);

// One line, with its end.
std::string EncodeVisit(const Visit& visit);

// In the order of the file. Lines that cannot be read are left out, such as one cut short by a
// crash.
std::vector<Visit> DecodeHistory(std::string_view data);

std::string EncodeHistory(const std::vector<Visit>& visits);

// Newest first, each address once a day, and without what is older than `days` (negative for no
// limit). `utc_offset` is the number of seconds that local time is ahead, for where a day starts.
std::vector<Visit> TidyHistory(std::vector<Visit> visits, int64_t now, int days,
                               int64_t utc_offset);

// The visits whose address or title has every word of the query, whatever the case.
std::vector<Visit> SearchHistory(const std::vector<Visit>& visits, std::wstring_view query);

// The number of the local day, to group visits by.
int64_t DayOf(int64_t time, int64_t utc_offset);

}  // namespace sill
