#include "core/suggestions.h"

#include <algorithm>
#include <cwctype>
#include <map>
#include <utility>

#include "core/lower_case.h"

namespace sill {
namespace {

constexpr int64_t kDay = 24 * 60 * 60;
constexpr int kMaxCount = 20;
constexpr int kBookmarkWeight = 20;

// Without what nobody types.
std::wstring Bare(std::wstring_view url) {
  std::wstring out = LowerCase(url);
  if (const size_t scheme = out.find(L"://"); scheme != std::wstring::npos)
    out.erase(0, scheme + 3);
  if (out.starts_with(L"www.")) out.erase(0, 4);
  return out;
}

bool StartsAWord(std::wstring_view text, std::wstring_view word) {
  for (size_t i = text.find(word); i != std::wstring_view::npos; i = text.find(word, i + 1)) {
    if (i == 0 || !std::iswalnum(static_cast<std::wint_t>(text[i - 1]))) return true;
  }
  return false;
}

}  // namespace

SuggestionSource::SuggestionSource(const std::vector<Visit>& visits,
                                   const std::vector<Visit>& bookmarks, int64_t now) {
  struct Seen {
    int count = 0;
    const Visit* last = nullptr;
    bool kept = false;
  };
  std::map<std::wstring_view, Seen> seen;
  for (const Visit& visit : visits) {
    Seen& s = seen[visit.url];
    ++s.count;
    if (!s.last || visit.time >= s.last->time) s.last = &visit;
  }
  for (const Visit& page : bookmarks) {
    Seen& s = seen[page.url];
    s.kept = true;
    if (!s.last) s.last = &page;
  }
  places_.reserve(seen.size());
  for (const auto& [url, s] : seen) {
    const int64_t age = now - s.last->time;
    const int fresh = age < kDay ? 10 : age < 7 * kDay ? 6 : age < 30 * kDay ? 3 : 0;
    places_.push_back(
        {.url = std::wstring(url),
         .title = s.last->title,
         .address = Bare(url),
         .words = LowerCase(s.last->title),
         .weight = std::min(s.count, kMaxCount) + fresh + (s.kept ? kBookmarkWeight : 0),
         .last = s.last->time});
  }
}

std::vector<Suggestion> SuggestionSource::Find(std::wstring_view text, size_t limit) const {
  const std::wstring typed = Bare(text);
  std::vector<std::wstring> words;
  for (size_t start = 0; (start = typed.find_first_not_of(L" \t", start)) != std::wstring::npos;) {
    const size_t end = std::min(typed.find_first_of(L" \t", start), typed.size());
    words.push_back(typed.substr(start, end - start));
    start = end;
  }
  if (words.empty()) return {};

  struct Match {
    int score;
    const Place* place;
  };
  std::vector<Match> matches;
  for (const Place& place : places_) {
    int score = place.weight;
    bool all = true;
    for (const std::wstring& word : words) {
      if (place.address.starts_with(word)) {
        score += 40;
      } else if (StartsAWord(place.words, word)) {
        score += 15;
      } else if (StartsAWord(place.address, word)) {
        score += 10;
      } else if (place.address.find(word) == std::wstring::npos &&
                 place.words.find(word) == std::wstring::npos) {
        all = false;
        break;
      }
    }
    if (!all) continue;
    // The start of a site before the pages in it.
    const size_t slash = place.address.find(L'/');
    if (slash == std::wstring::npos || slash + 1 == place.address.size()) score += 8;
    matches.push_back({score, &place});
  }
  const auto better = [](const Match& a, const Match& b) {
    if (a.score != b.score) return a.score > b.score;
    if (a.place->last != b.place->last) return a.place->last > b.place->last;
    return a.place->url < b.place->url;
  };
  const size_t count = std::min(limit, matches.size());
  std::partial_sort(matches.begin(), matches.begin() + static_cast<std::ptrdiff_t>(count),
                    matches.end(), better);
  std::vector<Suggestion> out;
  for (size_t i = 0; i < count; ++i)
    out.push_back({matches[i].place->url, matches[i].place->title});
  return out;
}

}  // namespace sill
