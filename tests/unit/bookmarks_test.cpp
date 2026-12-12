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

TEST(BookmarksKeepTheirFolders) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"A"});
  marks.Add({2, L"https://b.test/", L"B"}, L"  Work\t");
  marks.Add({3, L"https://c.test/", L"C"}, L"Play");
  marks.Add({4, L"https://d.test/", L"D"}, L"Work");
  CHECK(marks.loose() == std::vector<size_t>{0});
  CHECK((marks.folders() == std::vector<std::wstring>{L"Work", L"Play"}));
  CHECK((marks.In(L"Work") == std::vector<size_t>{1, 3}));
  const Bookmarks back = Bookmarks::Decode(marks.Encode());
  CHECK(back.items() == marks.items());
  CHECK(back.FolderOf(1) == L"Work");
  CHECK(back.FolderOf(0).empty());
  CHECK(back.folders() == marks.folders());
}

TEST(BookmarksAreEditedAndRefiled) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"A"}, L"Work");
  marks.Add({2, L"https://b.test/", L"B"});
  CHECK(!marks.Edit(L"https://a.test/", L"https://a.test/", L"A", L"Work"));
  CHECK(!marks.Edit(L"https://x.test/", L"https://x.test/", L"X", L""));
  CHECK(marks.Edit(L"https://b.test/", L"https://b.test/", L"Bee", L"Work"));  // goes last in it
  CHECK((marks.In(L"Work") == std::vector<size_t>{0, 1}));
  CHECK(marks.items()[1].title == L"Bee");
  CHECK(marks.Edit(L"https://a.test/", L"https://a.test/", L"A", L""));
  CHECK(marks.loose() == std::vector<size_t>{1});
  CHECK(marks.RenameFolder(L"Work", L"Jobs"));
  CHECK(!marks.RenameFolder(L"Work", L"Jobs"));
  CHECK(!marks.RenameFolder(L"Jobs", L"  "));
  CHECK(marks.folders() == std::vector<std::wstring>{L"Jobs"});
  CHECK(marks.RemoveFolder(L"Jobs"));
  CHECK(!marks.RemoveFolder(L""));
  CHECK(marks.folders().empty());
  CHECK(marks.loose().size() == 2);
  CHECK(marks.Remove(L"https://a.test/"));
  CHECK(marks.loose() == std::vector<size_t>{0});
}

TEST(BookmarksMoveInsideTheirFolder) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"A"}, L"Work");
  marks.Add({2, L"https://b.test/", L"B"}, L"News");
  marks.Add({3, L"https://c.test/", L"C"}, L"Work");
  marks.Add({4, L"https://d.test/", L"D"});
  marks.Add({5, L"https://e.test/", L"E"}, L"Work");
  const auto titles = [&marks] {
    std::wstring out;
    for (const Visit& mark : marks.items()) out += mark.title;
    return out;
  };
  CHECK(marks.MoveIn(L"Work", 0, 2));
  CHECK(titles() == L"CBEDA");
  CHECK((marks.folders() == std::vector<std::wstring>{L"Work", L"News"}));  // in the same order
  CHECK((marks.In(L"Work") == std::vector<size_t>{0, 2, 4}));
  CHECK(marks.MoveIn(L"Work", 2, 0));
  CHECK(titles() == L"ABCDE");
  CHECK(!marks.MoveIn(L"Work", 1, 1));
  CHECK(!marks.MoveIn(L"Work", 0, 3));
  CHECK(!marks.MoveIn(L"Other", 0, 1));
}

TEST(BookmarksAreFiledAndFoldersMoved) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"A"}, L"Work");
  marks.Add({2, L"https://b.test/", L"B"}, L"News");
  marks.Add({3, L"https://c.test/", L"C"});
  marks.Add({4, L"https://d.test/", L"D"}, L"Work");
  marks.Add({5, L"https://e.test/", L"E"}, L"Fun");
  const auto titles = [&marks] {
    std::wstring out;
    for (const Visit& mark : marks.items()) out += mark.title;
    return out;
  };
  using Names = std::vector<std::wstring>;
  CHECK(!marks.MoveFolder(L"Work", L"Work"));
  CHECK(!marks.MoveFolder(L"Work", L"None"));
  CHECK(marks.MoveFolder(L"Work", L"Fun"));
  CHECK((marks.folders() == Names{L"News", L"Fun", L"Work"}));
  CHECK(titles() == L"BECAD");  // the one outside folders where it was
  CHECK(marks.loose() == std::vector<size_t>{2});
  CHECK(marks.MoveFolder(marks.folders()[2], marks.folders()[0]));  // views of its own
  CHECK((marks.folders() == Names{L"Work", L"News", L"Fun"}));
  CHECK(titles() == L"ADCBE");
  // After the last one of its folder, and taking the first out of one leaves it in its place.
  CHECK(marks.File(L"https://c.test/", L"Work"));
  CHECK(titles() == L"ADCBE");
  CHECK(marks.File(L"https://e.test/", L"Work"));
  CHECK(titles() == L"ADCEB");
  CHECK(marks.File(L"https://a.test/", L"News"));
  CHECK(titles() == L"DCEBA");
  CHECK((marks.folders() == Names{L"Work", L"News"}));
  CHECK(marks.File(L"https://d.test/", L"New"));
  CHECK((marks.folders() == Names{L"Work", L"News", L"New"}));
  CHECK(marks.File(L"https://d.test/", L""));
  CHECK(titles() == L"CEBAD");
  CHECK(!marks.File(L"https://d.test/", L""));
  CHECK(!marks.File(L"https://x.test/", L"Work"));
}

TEST(BookmarksChangeAddress) {
  Bookmarks marks;
  marks.Add({1, L"https://a.test/", L"A"}, L"Work");
  marks.Add({2, L"https://b.test/", L"B"}, L"Work");
  CHECK(marks.Edit(L"https://a.test/", L"https://c.test/x", L"A", L"Work"));
  CHECK(marks.items()[0].url == L"https://c.test/x");  // in its place, with what else it had
  CHECK(marks.items()[0].time == 1);
  CHECK(marks.FolderOf(0) == L"Work");
  // Neither one that another has nor one that is not of the web: nothing at all changes.
  CHECK(!marks.Edit(L"https://b.test/", L"https://c.test/x", L"Bee", L""));
  CHECK(!marks.Edit(L"https://b.test/", L"file:///b", L"Bee", L""));
  CHECK(marks.items()[1].title == L"B");
  CHECK(marks.FolderOf(1) == L"Work");
  CHECK(marks.Edit(marks.items()[0].url, L"https://d.test/", L"D", L""));  // a view of its own
  CHECK(marks.items()[1].url == L"https://d.test/");
  CHECK(marks.FolderOf(1).empty());
}

TEST(BookmarkAddressesAreReadAsTyped) {
  CHECK(Bookmarks::AddressOf(L" a.test ") == L"https://a.test/");
  CHECK(Bookmarks::AddressOf(L"https://a.test") == L"https://a.test/");
  CHECK(Bookmarks::AddressOf(L"http://a.test/x?y#z") == L"http://a.test/x?y#z");
  CHECK(Bookmarks::AddressOf(L"localhost:80/x") == L"http://localhost:80/x");
  CHECK(Bookmarks::AddressOf(L"HTTPS://A.Test/Path?Q") == L"https://a.test/Path?Q");
  CHECK(Bookmarks::AddressOf(L"https://A.test?X") == L"https://a.test/?X");
  CHECK(Bookmarks::AddressOf(L"https://a.test#X/y") == L"https://a.test/#X/y");
  CHECK(Bookmarks::AddressOf(L"https://Me:Pw@A.test/@B") == L"https://Me:Pw@a.test/@B");
  CHECK(!Bookmarks::AddressOf(L""));
  CHECK(!Bookmarks::AddressOf(L"two words"));
  CHECK(!Bookmarks::AddressOf(L"word"));
  CHECK(!Bookmarks::AddressOf(L"https://"));
  CHECK(!Bookmarks::AddressOf(L"file:///c:/x"));
}

TEST(BookmarksOfThreeFieldsAndOfFourAreRead) {
  const Bookmarks marks =
      Bookmarks::Decode("1\thttps://a.test/\tA\tNews\r\n2\thttps://b.test/\tB\n");
  CHECK(marks.items().size() == 2);
  CHECK(marks.FolderOf(0) == L"News");
  CHECK(marks.items()[0].title == L"A");
  CHECK(marks.FolderOf(1).empty());
  CHECK(Bookmarks::FolderName(std::wstring(100, L'x')).size() == 60);
  CHECK(Bookmarks::FolderName(std::wstring(59, L'x') + L"\xD83D\xDE00").size() == 59);
}
