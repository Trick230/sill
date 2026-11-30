#include "core/bookmarks.h"

#include "test.h"

using namespace sill;

TEST(BookmarksPutTheNewestLastAndOnce) {
  Bookmarks marks;
  CHECK(marks.Add({1, L"https://a.test/", L"A"}));
  CHECK(marks.Add({2, L"https://b.test/", L"B"}));
  CHECK(!marks.Add({3, L"https://a.test/", L"A again"}));
  CHECK(!marks.Add({3, L"sill:history", L"History"}));
  CHECK(marks.items().size() == 2);
  CHECK(marks.items()[1].url == L"https://b.test/");
  CHECK(marks.Contains(L"https://a.test/"));
  CHECK(marks.Remove(L"https://a.test/"));
  CHECK(!marks.Remove(L"https://a.test/"));
  CHECK(!marks.Contains(L"https://a.test/"));
}

TEST(BookmarksComeBackAsTheyWere) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"Café\tand tab"});
  marks.Add({2, L"https://b.test/", L""});
  const Bookmarks back = Bookmarks::Decode(marks.Encode());
  CHECK(back.items().size() == 2);
  CHECK(back.items()[1].url == L"https://b.test/");
  CHECK(back.items()[0].title == L"Café and tab");
}

TEST(BookmarksMove) {
  Bookmarks marks;
  for (const wchar_t* url : {L"https://a.test/", L"https://b.test/", L"https://c.test/"}) {
    marks.Add({1, url, L""});
  }
  marks.Move(0, 2);
  CHECK(marks.items()[2].url == L"https://a.test/");
  marks.Move(2, 0);
  CHECK(marks.items()[0].url == L"https://a.test/");
  marks.Move(0, 3);
  CHECK(marks.items()[0].url == L"https://a.test/");
}

TEST(BookmarksEditedByHandAreRead) {
  const Bookmarks marks = Bookmarks::Decode(
      "1\thttps://a.test/\tA\nnothing\n2\thttps://a.test/\tB\n3\thttps://c.test/\tC");
  CHECK(marks.items().size() == 2);
  CHECK(marks.items()[1].url == L"https://c.test/");
  CHECK(Bookmarks::Decode("").items().empty());
  CHECK(Bookmarks::Decode("\xEF\xBB\xBF"
                          "1\thttps://a.test/\tA\n")
            .items()
            .size() == 1);
}

TEST(BookmarksTakeTheTitleThatComesLater) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"Page before"});
  CHECK(marks.Retitle(L"https://a.test/", L"A"));
  CHECK(!marks.Retitle(L"https://a.test/", L"A"));
  CHECK(!marks.Retitle(L"https://b.test/", L"B"));
  CHECK(marks.items()[0].title == L"A");
}
