#include "core/history.h"

#include <algorithm>
#include <cwctype>
#include <set>
#include <utility>

#include "core/records.h"
#include "core/url_input.h"

namespace sill {
namespace {

constexpr int64_t kDay = 24 * 60 * 60;
constexpr size_t kMaxUrl = 2'048;  // longer ones are not for people to come back to
constexpr size_t kMaxTitle = 300;
constexpr size_t kMaxVisits = 100'000;  // far below what can be read

std::wstring Lower(std::wstring_view text) {
  std::wstring out(text);
  for (wchar_t& c : out) c = static_cast<wchar_t>(std::towlower(c));
  return out;
}

}  // namespace

bool IsWorthKeeping(std::wstring_view url) { return IsWebUrl(url) && url.size() <= kMaxUrl; }

std::string EncodeVisit(const Visit& visit) {
  return std::to_string(visit.time) + '\t' + ToField(visit.url) + '\t' +
         ToField(std::wstring_view(visit.title).substr(0, kMaxTitle)) + '\n';
}

std::string EncodeHistory(const std::vector<Visit>& visits) {
  std::string out;
  for (const Visit& visit : visits) out += EncodeVisit(visit);
  return out;
}

std::vector<Visit> DecodeHistory(std::string_view data) {
  std::vector<Visit> visits;
  while (!data.empty()) {
    const bool whole = data.find('\n') != std::string_view::npos;
    std::string_view line = TakeField(data, '\n');
    if (!whole) break;
    Visit visit;
    const auto time = ToNumber(TakeField(line, '\t'));
    visit.url = FromUtf8(TakeField(line, '\t'));
    visit.title = FromUtf8(line);
    if (!time || *time <= 0 || !IsWorthKeeping(visit.url)) continue;
    visit.time = *time;
    visits.push_back(std::move(visit));
  }
  return visits;
}

int64_t DayOf(int64_t time, int64_t utc_offset) {
  const int64_t local = time + utc_offset;
  return local >= 0 ? local / kDay : (local - kDay + 1) / kDay;
}

std::vector<Visit> TidyHistory(std::vector<Visit> visits, int64_t now, int days,
                               int64_t utc_offset) {
  std::ranges::stable_sort(visits, std::ranges::greater(), &Visit::time);
  std::set<std::pair<int64_t, std::wstring>> seen;
  std::vector<Visit> out;
  for (Visit& visit : visits) {
    if (out.size() == kMaxVisits) break;
    if (days >= 0 && visit.time < now - days * kDay) continue;
    if (seen.emplace(DayOf(visit.time, utc_offset), visit.url).second) {
      out.push_back(std::move(visit));
    }
  }
  return out;
}

std::vector<Visit> SearchHistory(const std::vector<Visit>& visits, std::wstring_view query) {
  std::vector<std::wstring> words;
  const std::wstring lower = Lower(query);
  size_t start = 0;
  while ((start = lower.find_first_not_of(L" \t", start)) != std::wstring::npos) {
    const size_t end = lower.find_first_of(L" \t", start);
    words.push_back(lower.substr(start, end - start));
    if (end == std::wstring::npos) break;
    start = end;
  }
  std::vector<Visit> out;
  for (const Visit& visit : visits) {
    const std::wstring text = Lower(visit.title) + L'\n' + Lower(visit.url);
    const bool all = std::ranges::all_of(
        words, [&text](const std::wstring& word) { return text.find(word) != std::wstring::npos; });
    if (all) out.push_back(visit);
  }
  return out;
}

}  // namespace sill
