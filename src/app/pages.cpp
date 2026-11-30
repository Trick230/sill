#include "app/pages.h"

#include <algorithm>
#include <utility>

#include "core/url_input.h"
#include "platform/file.h"
#include "platform/shell.h"

namespace sill {
namespace {

enum Action {
  kOpen = 1,
  kRemove,
  kClearHistory,
  kOpenFile,
  kShowFile,
  kPause,
  kResume,
  kCancel,
  kRetry,
  kClearDownloads,
  kBlocking,
  kStrict,
  kBlockAgain,
  kBudget,
  kSuspend,
  kDiscard,
  kSearch,
  kRestore,
  kFolder,
  kFolderDefault,
  kAsk,
  kHistoryDays,
  kClearData,
};

constexpr size_t kMaxRows = 3'000;
constexpr uint64_t kConfirmMs = 700;

constexpr int64_t kBudgets[] = {400, 600, 900, 1'500, 3'000};
constexpr int64_t kMinutesToSuspend[] = {1, 2, 5, 15};
constexpr int64_t kMinutesToDiscard[] = {2, 5, 15, 30, 60, 240};
constexpr int kDaysOfHistory[] = {0, 7, 30, 90, 365, Settings::kForever};

// The one after the current value, from the start again after the last.
template <class T, size_t N>
T Next(const T (&values)[N], T current) {
  const auto it = std::ranges::upper_bound(values, current);
  return it == std::end(values) ? values[0] : *it;
}

// The same, for values that are not in order.
int NextDays(int current) {
  const auto it = std::ranges::find(kDaysOfHistory, current);
  if (it == std::end(kDaysOfHistory) || it + 1 == std::end(kDaysOfHistory)) {
    return kDaysOfHistory[0];
  }
  return *(it + 1);
}

PanelRow Section(std::wstring text) {
  PanelRow row;
  row.kind = PanelRow::Kind::kSection;
  row.text = std::move(text);
  return row;
}

PanelRow Note(std::wstring text) {
  PanelRow row;
  row.kind = PanelRow::Kind::kNote;
  row.text = std::move(text);
  return row;
}

PanelRow Switch(int action, std::wstring text, std::wstring detail, bool on) {
  PanelRow row;
  row.action = action;
  row.text = std::move(text);
  row.detail = std::move(detail);
  row.has_switch = true;
  row.on = on;
  return row;
}

PanelRow Choice(int action, std::wstring text, std::wstring value) {
  PanelRow row;
  row.text = std::move(text);
  row.buttons.push_back({action, std::move(value)});
  return row;
}

std::wstring Minutes(int64_t minutes) {
  if (minutes % 60 == 0) {
    return std::to_wstring(minutes / 60) + (minutes == 60 ? L" hour" : L" hours");
  }
  return std::to_wstring(minutes) + (minutes == 1 ? L" minute" : L" minutes");
}

std::wstring Days(int days) {
  if (days == Settings::kForever) return L"For ever";
  if (days == 0) return L"Keep none";
  if (days == 365) return L"1 year";
  return std::to_wstring(days) + L" days";
}

std::wstring StateText(const Download& d, bool exists) {
  const std::wstring total = SizeText(d.total);
  switch (d.state) {
    case DownloadState::kRunning:
      return SizeText(d.received) + (total.empty() ? L"" : L" of " + total);
    case DownloadState::kPaused:
      return L"Paused, " + SizeText(d.received) + (total.empty() ? L"" : L" of " + total);
    case DownloadState::kDone:
      return exists ? SizeText(d.received) : L"The file was moved or deleted";
    case DownloadState::kCancelled:
      return L"Cancelled";
    default:
      return L"Failed";
  }
}

}  // namespace

Pages::Pages(Settings& settings, Downloads& downloads, std::wstring history_path)
    : settings_(settings), downloads_(downloads), history_path_(std::move(history_path)) {}

void Pages::Show(InternalPage page) {
  page_ = page;
  query_.clear();
  note_.clear();
  asked_ = 0;
  visits_.reset();
  targets_.clear();
  if (page != InternalPage::kNone) Refresh(true);
}

void Pages::Refresh(bool fresh) {
  targets_.clear();
  std::vector<PanelRow> rows;
  switch (page_) {
    case InternalPage::kHistory:
      rows = HistoryRows();
      break;
    case InternalPage::kDownloads:
      rows = DownloadRows();
      break;
    case InternalPage::kSettings:
      rows = SettingsRows();
      break;
    default:
      return;
  }
  targets_.resize(rows.size());  // rows that are about nothing
  callbacks_.show(TitleOf(page_), page_ == InternalPage::kHistory, std::move(rows), fresh);
}

bool Pages::Confirm(int action) {
  const uint64_t now = GetTickCount64();
  if (asked_ == action) {
    if (now - asked_at_ < kConfirmMs) return false;  // the second click of a double one
    asked_ = 0;
    return true;
  }
  asked_ = action;
  asked_at_ = now;
  return false;
}

void Pages::OnAction(size_t row, int action) {
  if (row >= targets_.size()) return;
  const Target target = targets_[row];
  if (action != asked_) asked_ = 0;
  if (page_ == InternalPage::kHistory) {
    OnHistoryAction(target, action);
  } else if (page_ == InternalPage::kDownloads) {
    OnDownloadAction(target, action);
  } else if (page_ == InternalPage::kSettings) {
    OnSettingsAction(target, action);
  }
}

void Pages::OnQuery(const std::wstring& query) {
  query_ = query;
  if (page_ == InternalPage::kHistory) Refresh(false);
}

void Pages::OnDownloadsChanged() {
  if (page_ == InternalPage::kDownloads) Refresh(false);
}

// History

std::optional<std::vector<Visit>> Pages::ReadHistory() const {
  if (!FileExists(history_path_)) return std::vector<Visit>();
  const auto data = ReadWholeFile(history_path_);
  if (!data) return std::nullopt;
  return DecodeHistory(*data);
}

void Pages::WriteHistory(const std::vector<Visit>& visits) const {
  // Without the version before, which has what was taken out.
  if (WriteFileAtomic(history_path_, EncodeHistory(visits))) {
    DeleteFileW((history_path_ + L".bak").c_str());
  }
}

void Pages::Record(const std::wstring& url, const std::wstring& title) {
  if (settings_.history_days == 0 || !IsWorthKeeping(url)) return;
  AppendFile(history_path_, EncodeVisit({UnixNow(), url, title}));
}

void Pages::TidyHistoryFile() {
  const auto visits = ReadHistory();
  if (!visits || visits->empty()) return;
  std::vector<Visit> tidy =
      TidyHistory(*visits, UnixNow(), settings_.history_days, UtcOffsetSeconds());
  std::ranges::reverse(tidy);  // the file is in the order of time
  if (tidy != *visits) WriteHistory(tidy);
}

std::vector<PanelRow> Pages::HistoryRows() {
  std::vector<PanelRow> rows;
  if (!visits_) {
    const auto read = ReadHistory();
    if (!read) {
      rows.push_back(Note(L"The history could not be read."));
      return rows;
    }
    // Shown even when it is off: it is there until the next start.
    const int days = settings_.history_days == 0 ? Settings::kForever : settings_.history_days;
    visits_ = TidyHistory(*read, UnixNow(), days, UtcOffsetSeconds());
  }
  std::vector<Visit> found;
  if (!query_.empty()) found = SearchHistory(*visits_, query_);
  const std::vector<Visit>& visits = query_.empty() ? *visits_ : found;
  if (visits.empty()) {
    rows.push_back(Note(!query_.empty()               ? L"Nothing matches."
                        : settings_.history_days == 0 ? L"History is off, in the settings."
                                                      : L"The pages you visit will be here."));
    return rows;
  }
  if (query_.empty() && settings_.history_days == 0) {
    rows.push_back(Note(L"History is off. What was kept goes away at the next start."));
  }
  if (query_.empty()) {
    PanelRow clear;
    clear.text = asked_ == kClearHistory ? L"Every visited page will be forgotten." : L"";
    clear.buttons.push_back(
        {kClearHistory, asked_ == kClearHistory ? L"Clear now" : L"Clear history"});
    rows.push_back(std::move(clear));
  }
  const int64_t offset = UtcOffsetSeconds();
  const int64_t today = DayOf(UnixNow(), offset);
  int64_t day = today + 1;
  std::vector<Target> targets(rows.size());
  for (const Visit& visit : visits) {
    if (rows.size() >= kMaxRows) break;
    const int64_t this_day = DayOf(visit.time, offset);
    if (this_day != day) {
      day = this_day;
      rows.push_back(Section(day == today       ? L"Today"
                             : day == today - 1 ? L"Yesterday"
                                                : DateText(visit.time)));
      targets.emplace_back();
    }
    PanelRow row;
    row.action = kOpen;
    row.text = visit.title.empty() ? DisplayHost(visit.url) : visit.title;
    row.detail = TimeText(visit.time) + L"   " + DisplayHost(visit.url);
    row.icon_url = visit.url;
    row.buttons.push_back({kRemove, L"Remove"});
    rows.push_back(std::move(row));
    targets.push_back({.time = visit.time, .url = visit.url, .download = 0});
  }
  targets_ = std::move(targets);
  return rows;
}

void Pages::OnHistoryAction(const Target& target, int action) {
  if (action == kOpen) {
    callbacks_.open(target.url);
    return;
  }
  if (action == kRemove) {
    // Every visit of that day, as the list shows one for all of them.
    const int64_t offset = UtcOffsetSeconds();
    const int64_t day = DayOf(target.time, offset);
    auto read = ReadHistory();
    if (!read) return;
    std::vector<Visit>& visits = *read;
    std::erase_if(visits, [&](const Visit& v) {
      return v.url == target.url && DayOf(v.time, offset) == day;
    });
    WriteHistory(visits);
    visits_.reset();
  } else if (action == kClearHistory && Confirm(action)) {
    WriteHistory({});
    visits_.reset();
  }
  Refresh(false);
}

// Downloads

std::vector<PanelRow> Pages::DownloadRows() {
  std::vector<PanelRow> rows;
  const auto& items = downloads_.list().items();
  if (items.empty()) {
    rows.push_back(Note(L"Downloads will be here."));
    return rows;
  }
  std::vector<Target> targets;
  if (downloads_.list().active_count() < items.size()) {
    PanelRow clear;
    clear.buttons.push_back({kClearDownloads, L"Clear finished"});
    rows.push_back(std::move(clear));
    targets.emplace_back();
  }
  for (const Download& d : items) {
    const bool exists = d.state == DownloadState::kDone && FileExists(d.path);
    PanelRow row;
    row.text = FileName(d.path);
    row.detail = StateText(d, exists) + L"   " + DisplayHost(d.url);
    row.icon_url = d.url;
    if (d.IsActive()) {
      row.progress = static_cast<float>(std::max(d.Progress(), 0.0));
      row.buttons.push_back(d.state == DownloadState::kPaused ? PanelButton{kResume, L"Resume"}
                                                              : PanelButton{kPause, L"Pause"});
      row.buttons.push_back({kCancel, L"Cancel"});
    } else {
      if (exists) {
        row.action = kOpenFile;
        row.buttons.push_back({kShowFile, L"Show in folder"});
      } else if (IsWebUrl(d.url)) {
        row.buttons.push_back({kRetry, L"Download again"});
      }
      row.buttons.push_back({kRemove, L"Remove"});
    }
    rows.push_back(std::move(row));
    targets.push_back({.time = d.time, .url = d.url, .download = d.id});
  }
  targets_ = std::move(targets);
  return rows;
}

void Pages::OnDownloadAction(const Target& target, int action) {
  const auto& items = downloads_.list().items();
  const auto it = std::ranges::find(items, target.download, &Download::id);
  const std::wstring path = it == items.end() ? L"" : it->path;
  switch (action) {
    case kOpenFile:
      OpenPath(callbacks_.window(), path);
      break;
    case kShowFile:
      ShowInFolder(path);
      break;
    case kPause:
      downloads_.Pause(target.download);
      break;
    case kResume:
      downloads_.Resume(target.download);
      break;
    case kCancel:
      downloads_.Cancel(target.download);
      break;
    case kRetry:
      callbacks_.open(target.url);
      break;
    case kRemove:
      downloads_.Remove(target.download);
      break;
    case kClearDownloads:
      downloads_.RemoveFinished();
      break;
    default:
      break;
  }
}

// Settings

std::vector<PanelRow> Pages::SettingsRows() {
  std::vector<PanelRow> rows;
  const Settings& s = settings_;
  if (!note_.empty()) rows.push_back(Note(note_));
  rows.push_back(Section(L"Blocking"));
  rows.push_back(Switch(kBlocking, L"Block ads and trackers", L"From the next start", s.blocking));
  rows.push_back(Switch(kStrict, L"Strict tracking prevention",
                        L"Turn off if sign-ins or embeds fail", s.strict));
  rows.push_back(Note(L"Ctrl+Shift+B turns blocking off for one site."));
  std::vector<Target> targets(rows.size());
  for (const std::wstring& site :
       s.blocking ? callbacks_.allowed_sites() : std::vector<std::wstring>()) {
    PanelRow row;
    row.text = site;
    row.detail = L"Not blocked";
    row.icon_url = L"https://" + site + L"/";
    row.buttons.push_back({kBlockAgain, L"Block again"});
    rows.push_back(std::move(row));
    targets.push_back({.time = 0, .url = site, .download = 0});
  }
  targets_ = std::move(targets);

  rows.push_back(Section(L"Memory"));
  rows.push_back(Choice(kBudget, L"Close idle pages above", std::to_wstring(s.budget_mb) + L" MB"));
  rows.push_back(Choice(kSuspend, L"Suspend a hidden page after", Minutes(s.suspend_minutes)));
  rows.push_back(Choice(kDiscard, L"Close a hidden page after", Minutes(s.discard_minutes)));

  rows.push_back(Section(L"Search and start"));
  rows.push_back(Choice(kSearch, L"Search with", s.Engine().name));
  rows.push_back(Switch(kRestore, L"Open the tabs of the last time", L"", s.restore_session));

  rows.push_back(Section(L"Downloads"));
  PanelRow folder;
  folder.text = L"Save to";
  folder.detail = s.download_dir.empty() ? DownloadsFolder() : s.download_dir;
  if (!s.download_dir.empty()) folder.buttons.push_back({kFolderDefault, L"Default"});
  folder.buttons.push_back({kFolder, L"Change"});
  rows.push_back(std::move(folder));
  rows.push_back(Switch(kAsk, L"Ask where to save each file", L"", s.ask_where));

  rows.push_back(Section(L"Privacy"));
  rows.push_back(Choice(kHistoryDays, L"Keep history for", Days(s.history_days)));
  PanelRow history;
  history.text = asked_ == kClearHistory ? L"Every visited page will be forgotten" : L"History";
  history.buttons.push_back(
      {kClearHistory, asked_ == kClearHistory ? L"Clear now" : L"Clear history"});
  rows.push_back(std::move(history));
  PanelRow data;
  data.text = asked_ == kClearData ? L"You will be signed out of every site" : L"Site data";
  data.detail = asked_ == kClearData ? L"" : L"Cookies, cache and what sites stored";
  data.buttons.push_back({kClearData, asked_ == kClearData ? L"Clear now" : L"Clear site data"});
  rows.push_back(std::move(data));
  return rows;
}

void Pages::OnSettingsAction(const Target& target, int action) {
  note_.clear();
  Settings& s = settings_;
  const Settings before = s;
  switch (action) {
    case kBlocking:
      s.blocking = !s.blocking;
      break;
    case kBlockAgain:
      callbacks_.block_again(target.url);
      break;
    case kStrict:
      s.strict = !s.strict;
      break;
    case kBudget:
      s.budget_mb = Next(kBudgets, s.budget_mb);
      break;
    case kSuspend:
      s.suspend_minutes = Next(kMinutesToSuspend, s.suspend_minutes);
      break;
    case kDiscard:
      s.discard_minutes = Next(kMinutesToDiscard, s.discard_minutes);
      break;
    case kSearch: {
      const auto engines = SearchEngines();
      const auto it = std::ranges::find_if(
          engines, [&s](const SearchEngine& engine) { return engine.id == s.search; });
      const bool last = it == engines.end() || it + 1 == engines.end();
      s.search = last ? engines.front().id : (it + 1)->id;
      break;
    }
    case kRestore:
      s.restore_session = !s.restore_session;
      break;
    case kFolder:
      if (const auto folder = PickFolder(
              callbacks_.window(), s.download_dir.empty() ? DownloadsFolder() : s.download_dir)) {
        s.download_dir = *folder;
      }
      break;
    case kFolderDefault:
      s.download_dir.clear();
      break;
    case kAsk:
      s.ask_where = !s.ask_where;
      break;
    case kHistoryDays:
      s.history_days = NextDays(s.history_days);
      break;
    case kClearHistory:
      if (Confirm(action)) {
        WriteHistory({});
        note_ = L"History cleared.";
      }
      break;
    case kClearData:
      if (Confirm(action)) {
        note_ = callbacks_.clear_browsing_data() ? L"Site data cleared."
                                                 : L"Open a page first, then clear.";
      }
      break;
    default:
      break;
  }
  if (!(s == before)) callbacks_.settings_changed();
  Refresh(false);
}

}  // namespace sill
