#include "core/download_list.h"
#include "core/history.h"
#include "core/settings.h"
#include "test.h"

using namespace sill;

namespace {

constexpr int64_t kDay = 24 * 60 * 60;
constexpr int64_t kNow = 1'800'000'000;

Visit At(int64_t time, std::wstring url, std::wstring title = L"t") {
  return {time, std::move(url), std::move(title)};
}

Download Named(const wchar_t* path, DownloadState state) {
  Download d;
  d.path = path;
  d.state = state;
  return d;
}

}  // namespace

TEST(SettingsRoundTrip) {
  Settings s;
  s.blocking = false;
  s.budget_mb = 900;
  s.search = "ecosia";
  s.download_dir = L"D:\\caf\u00e9 = x";
  s.history_days = Settings::kForever;
  s.new_tab_last = false;
  s.link_last = true;
  s.close_to_last = true;
  s.look = {.theme = ThemeChoice::kDark,
            .card = true,
            .column_right = true,
            .column_width = 200,
            .scale = 120,
            .glass = false,
            .motion = false};
  CHECK(DecodeSettings(EncodeSettings(s)) == s);
  CHECK(DecodeSettings(EncodeSettings(Settings())) == Settings());
}

TEST(SettingsFromOtherVersions) {
  const Settings s = DecodeSettings("sill-settings 1\nnew=1\nstrict=0\n");
  CHECK(!s.strict);
  CHECK(EncodeSettings(s).find("new=1\n") != std::string::npos);
  CHECK(DecodeSettings("") == Settings());
  CHECK(DecodeSettings("other\nstrict=0\n") == Settings());
}

TEST(SettingsFromWindowsEditors) {
  CHECK(!DecodeSettings("sill-settings 1\r\nstrict=0\r\n").strict);
}

TEST(SettingsOutOfRange) {
  const Settings s = DecodeSettings(
      "sill-settings 1\nbudget_mb=1\nsuspend_minutes=x\ndiscard_minutes=99999999\nhistory_days=-5\n"
      "search=none\nblocking=yes\n");
  CHECK(s.budget_mb == 300);
  CHECK(s.suspend_minutes == 1);
  CHECK(s.discard_minutes == 1'440);
  CHECK(s.history_days == Settings::kForever);
  CHECK(s.search == "google");
  CHECK(s.blocking);
  CHECK(DecodeSettings("sill-settings 1\ntheme=pink\nscale=900\n").look.scale == 140);
  CHECK(DecodeSettings("sill-settings 1\ntheme=pink\n").look.theme == ThemeChoice::kSystem);
}

TEST(HistoryRoundTrip) {
  const std::vector<Visit> visits = {At(5, L"https://a.example/", L"caf\u00e9"),
                                     At(6, L"http://b.example/x")};
  CHECK(DecodeHistory(EncodeHistory(visits)) == visits);
  CHECK(EncodeVisit(At(5, L"https://a.example/", L"a\tb\nc")) == "5\thttps://a.example/\ta b c\n");
}

TEST(HistoryIgnoresWhatItCannotRead) {
  CHECK(DecodeHistory("x\thttps://a.example/\tt\n5\tabout:blank\tt\n5\n\n").empty());
  CHECK(DecodeHistory("5\thttps://a.example/\tt\n6\thttps://b.exam").size() == 1);
  CHECK(!IsWorthKeeping(L"sill:history"));
  CHECK(!IsWorthKeeping(L"https://" + std::wstring(5'000, L'a')));
}

TEST(HistoryTidy) {
  const auto out = TidyHistory(
      {At(kNow - 100 * kDay, L"https://old.example/"),
       At(kNow - 10, L"https://a.example/", L"first"),
       At(kNow - 5, L"https://a.example/", L"second"), At(kNow - kDay, L"https://a.example/")},
      kNow, 90, 0);
  CHECK(out.size() == 2);
  CHECK(out[0].title == L"second");
  CHECK(out[1].time == kNow - kDay);
  CHECK(TidyHistory({At(1, L"https://a.example/")}, kNow, Settings::kForever, 0).size() == 1);
  CHECK(TidyHistory({At(kNow - 1, L"https://a.example/")}, kNow, 0, 0).empty());
}

TEST(HistoryDays) {
  CHECK(DayOf(kDay - 1, 0) == 0);
  CHECK(DayOf(kDay - 1, 3'600) == 1);
  CHECK(DayOf(-1, 0) == -1);
}

TEST(HistorySearch) {
  const std::vector<Visit> visits = {At(1, L"https://github.com/x", L"Sill browser"),
                                     At(2, L"https://b.example/", L"Other")};
  CHECK(SearchHistory(visits, L"  SILL github ").size() == 1);
  CHECK(SearchHistory(visits, L"sill other").empty());
  CHECK(SearchHistory(visits, L"").size() == 2);
  CHECK(SearchHistory({At(1, L"https://a.example/", L"\u00c1gua")}, L"\u00e1GUA").size() == 1);
}

TEST(DownloadsRoundTrip) {
  DownloadList list;
  Download d;
  d.path = L"D:\\x\\file.zip";
  d.url = L"https://a.example/file.zip";
  d.total = 10;
  d.received = 5;
  const uint32_t id = list.Add(d);
  CHECK(list.Find(id)->Progress() == 0.5);
  CHECK(list.active_count() == 1);
  CHECK(list.ActiveProgress() == 0.5f);
  CHECK(DownloadList().ActiveProgress() < 0);
  DownloadList again;
  again.Decode(list.Encode());
  CHECK(again.items().size() == 1);
  CHECK(again.items()[0].state == DownloadState::kFailed);  // it was under way
  CHECK(again.items()[0].path == d.path);
  list.Find(id)->state = DownloadState::kFailed;
  list.Find(id)->failure = DownloadFailure::kHarmful;
  again.Decode(list.Encode());
  CHECK(again.items().size() == 1 && again.items()[0].state == DownloadState::kFailed);
  CHECK(again.items()[0].failure == DownloadFailure::kHarmful);
  again.Decode("sill-downloads 1\n1\t10\t0\t0\tu\tp\n1\t99\t0\t0\tu\tp\n");
  CHECK(again.items().empty());
  CHECK(FailureText(DownloadFailure::kUnknown) == L"Failed");
  again.Decode("other\n");
  CHECK(again.items().empty());
}

TEST(DownloadsThatMayBeAskedAbout) {
  CHECK(MayBeAskedAbout(L"D:/x.y/Setup.EXE") && MayBeAskedAbout(L"a.tar.gz"));
  CHECK(!MayBeAskedAbout(L"D:/x.exe/file") && !MayBeAskedAbout(L"a.pdf") && !MayBeAskedAbout(L""));
  Download d;
  d.received = d.total = 5;
  CHECK(d.IsBeingChecked());
  d.received = 4;
  CHECK(!d.IsBeingChecked());
}

TEST(DownloadsKeepTheActiveOnes) {
  DownloadList list;
  const uint32_t first = list.Add(Named(L"a", DownloadState::kRunning));
  for (size_t i = 0; i < DownloadList::kMax + 5; ++i) {
    list.Add(Named(L"b", DownloadState::kDone));
  }
  CHECK(list.items().size() == DownloadList::kMax);
  CHECK(list.Find(first));
  list.Remove(first);  // not while it runs
  CHECK(list.Find(first));
  list.RemoveFinished();
  CHECK(list.items().size() == 1);
}

TEST(DownloadTexts) {
  CHECK(SizeText(999) == L"999 B");
  CHECK(SizeText(1'000) == L"1.0 KB");
  CHECK(SizeText(12'345'678) == L"12.3 MB");
  CHECK(SizeText(999'960) == L"1.0 MB");
  CHECK(SizeText(-1).empty());
  CHECK(FileName(L"D:\\a\\b.zip") == L"b.zip");
  CHECK(FileName(L"b.zip") == L"b.zip");
  CHECK(Download{}.Progress() < 0);
}
