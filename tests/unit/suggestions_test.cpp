#include "core/suggestions.h"

#include "test.h"

using namespace sill;

namespace {

constexpr int64_t kDay = 24 * 60 * 60;
constexpr int64_t kNow = 1'800'000'000;

const std::vector<Visit>& Visits() {
  static const std::vector<Visit> visits = {
      {kNow - 5, L"https://www.github.com/", L"GitHub"},
      {kNow - 50 * kDay, L"https://github.com/x/sill/issues", L"Issues of sill"},
      {kNow - 50, L"https://example.com/git", L"About git"},
      {kNow - 90, L"https://news.example.org/a", L"Café opens"},
      {kNow - 95, L"https://news.example.org/a", L"Old title"},
  };
  return visits;
}

std::vector<std::wstring> Found(std::wstring_view text, size_t limit = 6) {
  std::vector<std::wstring> urls;
  for (const Suggestion& s : SuggestionSource(Visits(), {}, kNow).Find(text, limit)) {
    urls.push_back(s.url);
  }
  return urls;
}

}  // namespace

TEST(SuggestionsPutTheSiteFirst) {
  const auto urls = Found(L"git");
  CHECK(urls.size() == 3);
  CHECK(urls[0] == L"https://www.github.com/");
  CHECK(urls[1] == L"https://github.com/x/sill/issues");
  CHECK(urls[2] == L"https://example.com/git");
}

TEST(SuggestionsNeedEveryWord) {
  CHECK(Found(L"github issues").size() == 1);
  CHECK(Found(L"issues nothing").empty());
  CHECK(Found(L"").empty());
  CHECK(Found(L"   ").empty());
}

TEST(SuggestionsIgnoreTheSchemeAndCase) {
  CHECK(Found(L"https://www.GITHUB.com").size() == 2);
  CHECK(Found(L"CAFÉ").size() == 1);
}

TEST(SuggestionsOneForEachAddress) {
  const auto found = SuggestionSource(Visits(), {}, kNow).Find(L"news", 6);
  CHECK(found.size() == 1);
  CHECK(found[0].title == L"Café opens");  // the latest one
}

TEST(SuggestionsLimit) {
  CHECK(Found(L"e", 2).size() == 2);
  CHECK(SuggestionSource({}, {}, kNow).Find(L"a", 6).empty());
}

TEST(SuggestionsPutBookmarksBeforeSimilarPages) {
  const std::vector<Visit> bookmarks = {
      {kNow - 900 * kDay, L"https://old.test/gitlab", L"Git lab"}};
  const auto urls = SuggestionSource(Visits(), bookmarks, kNow).Find(L"about", 6);
  CHECK(urls.size() == 1);
  const auto found = SuggestionSource(Visits(), bookmarks, kNow).Find(L"git", 6);
  CHECK(found.size() == 4);
  CHECK(found[2].url == L"https://old.test/gitlab");
  CHECK(SuggestionSource({}, bookmarks, kNow).Find(L"lab", 6).size() == 1);
}
