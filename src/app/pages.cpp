#include "app/pages.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

#include "core/filter_lists.h"
#include "core/lower_case.h"
#include "core/update.h"
#include "core/url_input.h"
#include "core/utf.h"
#include "platform/browser_import.h"
#include "platform/file.h"
#include "platform/shell.h"
#include "ui/suggestion_list.h"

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
  kAnswer,
  kCancel,
  kRetry,
  kClearDownloads,
  kBlocking,
  kStrict,
  kBlockAgain,
  kForgetPermission,
  kRemoveExtension,
  kOptionsExtension,
  kEnableExtension,
  kMakeDefault,
  kInstall,
  kCopyPassword,
  kRemovePassword,
  kImportPasswords,
  kSavePasswords,
  kImportBrowser,
  kOpenSpace,
  kRenameSpace,
  kDeleteSpace,
  kNewSpace,
  kRenameProfile,
  kDeleteProfile,
  kNewProfile,
  kEditBookmark,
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
  kTheme,
  kPageCard,
  kTabsPlace,
  kColumnSide,
  kColumnWidth,
  kScale,
  kGlass,
  kMotion,
  kNewTabPlace,
  kLinkPlace,
  kAfterClose,
  kBookmarksOver,
  kToggleList,
  kAllRegions,
  kEditFilters,
  kCountBlocked,
  kNewAddress,
  kNewCard,
  kEditForm,
  kRemoveForm,
  kCategory,  // and on, one for each
};

enum Category {
  kGeneral,
  kAppearance,
  kTabsCategory,
  kSpacesCategory,
  kMemory,
  kExtensionsCategory,
  kDownloadsCategory,
  kBlockingCategory,
  kPasswordsCategory,
  kFormsCategory,
  kPrivacy,
  kKeyboard,
  kAbout
};

struct CategoryLook {
  const wchar_t* glyph;
  const wchar_t* name;
};
constexpr CategoryLook kCategories[] = {
    {L"\uE713", L"General"},   {L"\uE790", L"Appearance"},
    {L"\uE737", L"Tabs"},      {L"\uE716", L"Profiles and spaces"},
    {L"\uE950", L"Memory"},    {L"\uEA86", L"Extensions"},
    {L"\uE896", L"Downloads"}, {L"\uEA18", L"Blocking"},
    {L"\uE8D7", L"Passwords"}, {L"\uE779", L"Addresses and cards"},
    {L"\uE72E", L"Privacy"},   {L"\uE765", L"Keyboard and mouse"},
    {L"\uE946", L"About"},
};

constexpr size_t kMaxRows = 3'000;
constexpr size_t kMaxSuggestionBytes = 2 << 20;  // of the end of the history
constexpr size_t kPopoverItems = 8;
constexpr wchar_t kGlyphCross[] = L"\uE711";
constexpr wchar_t kGlyphFolder[] = L"\uE838";
constexpr wchar_t kGlyphAgain[] = L"\uE72C";
constexpr uint64_t kConfirmMs = 700;
constexpr int64_t kNewBookmarkSeconds = 30;

constexpr int64_t kBudgets[] = {400, 600, 900, 1'500, 3'000};
constexpr int64_t kMinutesToSuspend[] = {1, 2, 5, 15};
constexpr int64_t kMinutesToDiscard[] = {2, 5, 15, 30, 60, 240};
constexpr int kColumnWidths[] = {200, 232, 280};
constexpr int kScales[] = {100, 108, 120};
constexpr int kDaysOfHistory[] = {0, 7, 30, 90, 365, Settings::kForever};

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

PanelRow Card(const wchar_t* glyph, std::wstring text, std::wstring detail) {
  PanelRow row;
  row.card = true;
  row.glyph = glyph;
  row.text = std::move(text);
  row.detail = std::move(detail);
  return row;
}

PanelRow Switch(int action, const wchar_t* glyph, std::wstring text, std::wstring detail, bool on) {
  PanelRow row = Card(glyph, std::move(text), std::move(detail));
  row.action = action;
  row.has_switch = true;
  row.on = on;
  return row;
}

// The action of a choice says which one it is.
constexpr int kChoice = 1'000;

template <class T, size_t N>
PanelRow Choices(int action, const wchar_t* glyph, std::wstring text, std::wstring detail,
                 const T (&values)[N], T current, std::wstring (*name)(T)) {
  PanelRow row = Card(glyph, std::move(text), std::move(detail));
  row.choices = true;
  for (size_t i = 0; i < N; ++i) {
    row.buttons.push_back({.action = action + kChoice * static_cast<int>(i + 1),
                           .text = name(values[i]),
                           .on = values[i] == current});
  }
  return row;
}

std::wstring Minutes(int64_t minutes) {
  if (minutes % 60 == 0) {
    return std::to_wstring(minutes / 60) + L" h";
  }
  return std::to_wstring(minutes) + L" min";
}

std::wstring Percent(int scale) {
  return scale == 100 ? L"Small" : scale == 108 ? L"Normal" : L"Large";
}

std::wstring Megabytes(int64_t mb) {
  return mb < 1'000
             ? std::to_wstring(mb) + L" MB"
             : std::to_wstring(mb / 1'000) + L"." + std::to_wstring(mb % 1'000 / 100) + L" GB";
}

std::wstring Days(int days) {
  if (days == Settings::kForever) return L"Always";
  if (days == 0) return L"Off";
  if (days == 365) return L"1 year";
  return std::to_wstring(days) + L" days";
}

std::wstring StateText(const Download& d, bool exists) {
  const std::wstring total = SizeText(d.total);
  switch (d.state) {
    case DownloadState::kRunning:
      if (d.IsBeingChecked()) return L"Being checked, " + total;
      return SizeText(d.received) + (total.empty() ? L"" : L" of " + total);
    case DownloadState::kPaused:
      return L"Paused, " + SizeText(d.received) + (total.empty() ? L"" : L" of " + total);
    case DownloadState::kDone:
      return exists ? SizeText(d.received) : L"The file was moved or deleted";
    case DownloadState::kCancelled:
      return L"Cancelled";
    default:
      return FailureText(d.failure);
  }
}

}  // namespace

void Pages::SetStore(std::wstring history_path, std::wstring bookmarks_path) {
  suggestions_.reset();
  visits_.reset();
  history_path_ = std::move(history_path);
  if (bookmarks_path != bookmarks_path_) {
    bookmarks_path_ = std::move(bookmarks_path);
    LoadBookmarks();
  }
  asked_ = 0;
  // What is in front was of the one before.
  if (page_ == InternalPage::kHistory || page_ == InternalPage::kBookmarks) Refresh(true);
}

void Pages::UseBookmarksOf(const Pages& other) {
  if (bookmarks_path_ != other.bookmarks_path_) return;
  bookmarks_ = other.bookmarks_;
  bookmarks_read_ = other.bookmarks_read_;
  suggestions_.reset();
  if (page_ == InternalPage::kBookmarks) Refresh(false);
}

void Pages::OnHistoryChanged(const Pages& other) {
  if (history_path_ != other.history_path_) return;
  suggestions_.reset();
  visits_.reset();
  if (page_ == InternalPage::kHistory) Refresh(false);
}

void Pages::LoadBookmarks() {
  bookmarks_ = {};
  const bool exists = FileExists(bookmarks_path_);
  const auto data = ReadWholeFile(bookmarks_path_);
  bookmarks_read_ = data || !exists;
  if (!bookmarks_read_) return;
  if (data) bookmarks_ = Bookmarks::Decode(*data);
  if (!bookmarks_.items().empty() || (data && data->empty())) return;
  // Lost or damaged. What could not be understood is kept: the next save must not destroy it.
  if (exists) {
    CopyFileW(bookmarks_path_.c_str(), (bookmarks_path_ + L".unreadable").c_str(), FALSE);
  }
  if (const auto before = ReadWholeFile(bookmarks_path_ + L".bak")) {
    bookmarks_ = Bookmarks::Decode(*before);
  }
}

void Pages::Show(InternalPage page) {
  if (page == InternalPage::kSettings) {
    callbacks_.refresh_permissions();
    other_browsers_.clear();
    for (const OtherBrowser& browser : OtherBrowsers()) other_browsers_.push_back(browser.name);
  }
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
  PanelPage page;
  page.title = TitleOf(page_);
  switch (page_) {
    case InternalPage::kHistory:
      page.rows = HistoryRows();
      page.search = L"Type to search";
      break;
    case InternalPage::kBookmarks:
      page.rows = BookmarkRows();
      page.search = L"Type to search";
      break;
    case InternalPage::kDownloads:
      page.rows = DownloadRows();
      break;
    case InternalPage::kSettings:
      ShowSettings(fresh);
      return;
    default:
      return;
  }
  targets_.resize(page.rows.size());  // rows that are about nothing
  callbacks_.show(std::move(page), fresh);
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
  if (page_ == InternalPage::kSettings && action >= kCategory && action < kChoice) {
    category_ = action - kCategory;
    query_.clear();
    note_.clear();
    asked_ = 0;
    Refresh(true);
    return;
  }
  if (row >= targets_.size()) return;
  const Target target = targets_[row];
  if (action != asked_) asked_ = 0;
  if (page_ == InternalPage::kHistory) {
    OnHistoryAction(target, action);
  } else if (page_ == InternalPage::kBookmarks) {
    OnBookmarkAction(target, action);
  } else if (page_ == InternalPage::kDownloads) {
    OnDownloadAction(target, action);
  } else if (page_ == InternalPage::kSettings) {
    OnSettingsAction(target, action);
  }
}

void Pages::OnQuery(const std::wstring& query) {
  query_ = query;
  note_.clear();
  if (page_ != InternalPage::kNone && page_ != InternalPage::kDownloads) Refresh(false);
}

void Pages::OnDownloadsChanged() {
  if (page_ == InternalPage::kDownloads) Refresh(false);
}

// History

std::optional<std::vector<Visit>> Pages::ReadHistory() const {
  if (history_path_.empty() || !FileExists(history_path_)) return std::vector<Visit>();
  const auto data = ReadWholeFile(history_path_);
  if (!data) return std::nullopt;
  return DecodeHistory(*data);
}

void Pages::WriteHistory(const std::vector<Visit>& visits) {
  suggestions_.reset();  // it would offer what was taken out
  if (history_path_.empty()) return;
  // Without the version before, which has what was taken out.
  if (WriteFileAtomic(history_path_, EncodeHistory(visits))) {
    DeleteOneFile(history_path_ + L".bak");
  }
}

void Pages::Record(const std::wstring& history_path, const std::wstring& url,
                   const std::wstring& title) {
  if (history_path.empty()) return;
  // Kept while it was loading, under the title of the page before.
  const auto& kept = bookmarks_.items();
  const auto mark = std::ranges::find(kept, url, &Visit::url);
  if (history_path == history_path_ && mark != kept.end() &&
      UnixNow() - mark->time < kNewBookmarkSeconds) {
    Bookmarks changed = bookmarks_;
    if (changed.Retitle(url, title)) SaveBookmarks(std::move(changed));
  }
  if (settings_.history_days == 0 || !IsWorthKeeping(url)) return;
  AppendFile(history_path, EncodeVisit({UnixNow(), url, title}));
}

void Pages::TidyHistoryFile(std::wstring path) {
  // As if it were the one in front.
  std::swap(path, history_path_);
  TidyOwnHistory();
  std::swap(path, history_path_);
}

void Pages::TidyOwnHistory() {
  const auto visits = ReadHistory();
  if (!visits || visits->empty()) return;
  std::vector<Visit> tidy =
      TidyHistory(*visits, UnixNow(), settings_.history_days, UtcOffsetSeconds());
  std::ranges::reverse(tidy);  // the file is in the order of time
  if (tidy != *visits) WriteHistory(tidy);
}

std::vector<Visit> Pages::RecentVisits() const {
  if (settings_.history_days == 0) return {};
  const std::string data = ReadWholeFile(history_path_).value_or("");
  std::string_view recent = data;
  if (recent.size() > kMaxSuggestionBytes) {
    recent.remove_prefix(recent.size() - kMaxSuggestionBytes);
    recent.remove_prefix(std::min(recent.find('\n'), recent.size() - 1) + 1);
  }
  return DecodeHistory(recent);
}

std::vector<Suggestion> Pages::Suggest(const std::wstring& text) {
  if (text.empty()) return {};
  if (!suggestions_) {
    suggestions_.emplace(RecentVisits(), bookmarks_.items(), UnixNow());
  }
  return suggestions_->Find(text, SuggestionList::kMaxRows);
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
    row.remove = kRemove;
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
    callbacks_.history_changed();
  } else if (action == kClearHistory && Confirm(action)) {
    WriteHistory({});
    visits_.reset();
    callbacks_.history_changed();
  }
  Refresh(false);
}

// Bookmarks

bool Pages::SaveBookmarks(Bookmarks bookmarks) {
  if (!bookmarks_read_ || !WriteFileAtomic(bookmarks_path_, bookmarks.Encode())) return false;
  bookmarks_ = std::move(bookmarks);
  suggestions_.reset();
  callbacks_.bookmarks_changed();
  if (page_ == InternalPage::kBookmarks) Refresh(false);
  return true;
}

void Pages::ToggleBookmark(const std::wstring& url, const std::wstring& title) {
  Bookmarks changed = bookmarks_;
  if (changed.Remove(url) || changed.Add({UnixNow(), url, title})) {
    if (!SaveBookmarks(std::move(changed))) MessageBeep(MB_ICONWARNING);
  }
}

void Pages::MoveBookmark(size_t from, size_t to) {
  Bookmarks changed = bookmarks_;
  changed.Move(from, to);
  if (!SaveBookmarks(std::move(changed))) MessageBeep(MB_ICONWARNING);
}

void Pages::RemoveBookmark(const std::wstring& url) {
  Bookmarks changed = bookmarks_;
  if (changed.Remove(url) && !SaveBookmarks(std::move(changed))) MessageBeep(MB_ICONWARNING);
}

void Pages::EditBookmark(const std::wstring& url, const std::wstring& address,
                         const std::wstring& title, const std::wstring& folder) {
  Bookmarks changed = bookmarks_;
  if (changed.Edit(url, address, title, folder) && !SaveBookmarks(std::move(changed))) {
    MessageBeep(MB_ICONWARNING);
  }
}

void Pages::RenameFolder(const std::wstring& from, const std::wstring& to) {
  Bookmarks changed = bookmarks_;
  if (!changed.RenameFolder(from, to)) return;
  // Before saving, which shows the card again.
  const std::wstring shown = popover_folder_;
  if (shown == from) popover_folder_ = Bookmarks::FolderName(to);
  if (!SaveBookmarks(std::move(changed))) {
    popover_folder_ = shown;
    MessageBeep(MB_ICONWARNING);
  }
}

void Pages::FileBookmark(const std::wstring& url, const std::wstring& folder) {
  Bookmarks changed = bookmarks_;
  if (changed.File(url, folder) && !SaveBookmarks(std::move(changed))) MessageBeep(MB_ICONWARNING);
}

void Pages::MoveFolder(const std::wstring& from, const std::wstring& to) {
  Bookmarks changed = bookmarks_;
  if (changed.MoveFolder(from, to) && !SaveBookmarks(std::move(changed))) {
    MessageBeep(MB_ICONWARNING);
  }
}

void Pages::RemoveFolder(const std::wstring& folder) {
  Bookmarks changed = bookmarks_;
  if (changed.RemoveFolder(folder) && !SaveBookmarks(std::move(changed))) {
    MessageBeep(MB_ICONWARNING);
  }
}

std::vector<PanelRow> Pages::BookmarkRows() {
  std::vector<PanelRow> rows;
  if (!bookmarks_read_) {
    rows.push_back(Note(L"The bookmarks could not be read."));
    return rows;
  }
  if (!note_.empty()) rows.push_back(Note(note_));
  const std::vector<Visit>& all = bookmarks_.items();
  // Indexes into all, with the folder before its first one; those outside folders come first.
  std::vector<size_t> shown;
  if (query_.empty()) {
    shown = bookmarks_.loose();
    for (const std::wstring& folder : bookmarks_.folders()) {
      std::ranges::copy(bookmarks_.In(folder), std::back_inserter(shown));
    }
  } else {
    for (const Visit& page : SearchHistory(all, query_)) {
      shown.push_back(
          static_cast<size_t>(std::ranges::find(all, page.url, &Visit::url) - all.begin()));
    }
  }
  if (shown.empty()) {
    rows.push_back(Note(query_.empty()
                            ? L"Ctrl+D, or the star beside the address, keeps a page here."
                            : L"Nothing matches."));
    return rows;
  }
  std::vector<Target> targets(rows.size());
  const std::wstring* folder = nullptr;
  for (const size_t index : shown) {
    if (rows.size() + 1 >= kMaxRows) break;  // room for a heading too
    const Visit& page = all[index];
    const std::wstring& in = bookmarks_.FolderOf(index);
    if (query_.empty() && !in.empty() && (!folder || *folder != in)) {
      folder = &in;
      rows.push_back(Section(in));
      targets.emplace_back();
    }
    PanelRow row;
    row.action = kOpen;
    row.text = page.title.empty() ? DisplayHost(page.url) : page.title;
    row.detail = DisplayHost(page.url);
    if (!query_.empty() && !in.empty()) row.detail = in + L"   " + row.detail;
    row.icon_url = page.url;
    row.remove = kRemove;
    row.buttons.push_back({kEditBookmark, L"Edit"});
    row.buttons.push_back({kRemove, L"Remove"});
    rows.push_back(std::move(row));
    targets.push_back({.time = page.time, .url = page.url, .download = 0});
  }
  targets_ = std::move(targets);
  return rows;
}

void Pages::OnBookmarkAction(const Target& target, int action) {
  if (action == kOpen) {
    callbacks_.open_bookmark(target.url);
    return;
  }
  if (action == kEditBookmark) {
    callbacks_.edit_bookmark(target.url);
    return;
  }
  if (action != kRemove) return;
  Bookmarks changed = bookmarks_;
  changed.Remove(target.url);
  const bool saved = SaveBookmarks(std::move(changed));
  if (!saved) MessageBeep(MB_ICONWARNING);
  if (page_ != InternalPage::kBookmarks) return;
  note_ = saved ? L"" : L"The bookmarks could not be saved.";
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
      row.buttons.push_back(d.IsBeingChecked() && downloads_.CanAnswer(d.id)
                                ? PanelButton{kAnswer, L"Look"}
                            : d.state == DownloadState::kPaused ? PanelButton{kResume, L"Resume"}
                                                                : PanelButton{kPause, L"Pause"});
      row.buttons.push_back({kCancel, L"Cancel"});
    } else {
      if (exists) {
        row.action = kOpenFile;
        row.buttons.push_back({kShowFile, L"Show in folder"});
      } else if (IsWebUrl(d.url) && d.failure != DownloadFailure::kHarmful) {
        row.buttons.push_back({kRetry, L"Download again"});
      }
      row.remove = kRemove;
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
    case kAnswer:
      downloads_.Answer(target.download);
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

// The cards

PopoverPage Pages::MakePopover(InternalPage which) {
  popover_page_ = which;
  popover_targets_.clear();
  PopoverPage page;
  page.title = TitleOf(which);
  const auto add = [&](PopoverItem item, Target target) {
    page.items.push_back(std::move(item));
    popover_targets_.push_back(std::move(target));
  };
  if (which == InternalPage::kHistory) {
    page.all = L"All history";
    page.empty = settings_.history_days == 0 ? L"History is off, in the settings."
                                             : L"The pages you visit will be here.";
    std::vector<Visit> visits = RecentVisits();
    const int64_t offset = UtcOffsetSeconds();
    const int64_t today = DayOf(UnixNow(), offset);
    while (!visits.empty() && page.items.size() < kPopoverItems) {
      const Visit visit = std::move(visits.back());
      visits.pop_back();
      if (std::ranges::find(popover_targets_, visit.url, &Target::url) != popover_targets_.end()) {
        continue;
      }
      const std::wstring host = DisplayHost(visit.url);
      const bool is_today = DayOf(visit.time, offset) == today;
      add({.text = visit.title.empty() ? host : visit.title,
           .detail = (is_today ? TimeText(visit.time) : DateText(visit.time)) + L"   " + host,
           .icon_url = visit.url},
          {.time = visit.time, .url = visit.url, .action = kOpen});
    }
  } else if (which == InternalPage::kBookmarks) {
    page.all = L"All bookmarks";
    page.empty = L"Ctrl+D, or the star, keeps a page here.";
    std::vector<Visit> items;
    if (std::ranges::find(bookmarks_.folders(), popover_folder_) == bookmarks_.folders().end()) {
      popover_folder_.clear();  // removed, emptied, or of another profile: the latest instead
    }
    if (popover_folder_.empty()) {
      items = bookmarks_.items();
      std::ranges::stable_sort(items, std::ranges::greater(), &Visit::time);
      if (items.size() > kPopoverItems) items.resize(kPopoverItems);
    } else {  // a folder, in its own order: as many as there is room for
      page.title = popover_folder_;
      page.empty = L"Nothing is in this folder.";
      page.movable = true;
      for (const size_t i : bookmarks_.In(popover_folder_)) items.push_back(bookmarks_.items()[i]);
    }
    for (const Visit& mark : items) {
      const std::wstring host = DisplayHost(mark.url);
      PopoverItem item{.text = mark.title.empty() ? host : mark.title, .icon_url = mark.url};
      if (!page.movable) {  // a folder shows the names alone, and the menu removes
        item.detail = host;
        item.side = kGlyphCross;
        item.side_name = L"Remove bookmark";
      }
      add(std::move(item), {.url = mark.url, .action = kOpen, .side = kRemove});
    }
  } else if (which == InternalPage::kDownloads) {
    page.all = L"All downloads";
    page.empty = L"Downloads will be here.";
    for (const Download& d : downloads_.list().items()) {
      if (page.items.size() == kPopoverItems) break;
      const bool exists = d.state == DownloadState::kDone && FileExists(d.path);
      PopoverItem item{.text = FileName(d.path),
                       .detail = StateText(d, exists) + L"   " + DisplayHost(d.url),
                       .icon_url = d.url};
      Target target{.url = d.url, .download = d.id};
      if (d.IsActive()) {
        item.progress = static_cast<float>(std::max(d.Progress(), 0.0));
        if (d.IsBeingChecked() && downloads_.CanAnswer(d.id)) target.action = kAnswer;
        item.side = kGlyphCross;
        target.side = kCancel;
        item.side_name = L"Cancel";
      } else if (exists) {
        item.side = kGlyphFolder;
        item.side_name = L"Show in folder";
        target.action = kOpenFile;
        target.side = kShowFile;
      } else if (IsWebUrl(d.url) && d.failure != DownloadFailure::kHarmful) {
        item.side = kGlyphAgain;
        item.side_name = L"Download again";
        target.side = kRetry;
      } else {
        item.side = kGlyphCross;
        target.side = kRemove;
        item.side_name = L"Remove from the list";
      }
      add(std::move(item), std::move(target));
    }
  }
  return page;
}

void Pages::MoveInPopover(size_t from, size_t to) {
  Bookmarks changed = bookmarks_;
  if (changed.MoveIn(popover_folder_, from, to) && !SaveBookmarks(std::move(changed))) {
    MessageBeep(MB_ICONWARNING);
  }
}

std::wstring Pages::PopoverUrl(size_t index) const {
  return index < popover_targets_.size() ? popover_targets_[index].url : std::wstring();
}

void Pages::OnPopover(bool side, size_t index) {
  if (index >= popover_targets_.size()) return;
  const Target target = popover_targets_[index];
  const int action = side ? target.side : target.action;
  if (action == 0) return;
  if (popover_page_ == InternalPage::kHistory) {
    OnHistoryAction(target, action);
  } else if (popover_page_ == InternalPage::kBookmarks) {
    OnBookmarkAction(target, action);
  } else if (popover_page_ == InternalPage::kDownloads) {
    OnDownloadAction(target, action);
  }
}

// Settings

std::vector<Pages::Setting> Pages::AllSettings() const {
  std::vector<Setting> out;
  const Settings& s = settings_;
  const auto add = [&out](Category category, PanelRow row) {
    out.push_back({.category = category, .row = std::move(row), .target = {}});
  };
  PanelRow search = Card(L"\uE721", L"Search with", L"For what you type that is not an address");
  search.choices = true;
  const auto engines = SearchEngines();
  for (size_t i = 0; i < engines.size(); ++i) {
    search.buttons.push_back({.action = kSearch + kChoice * static_cast<int>(i + 1),
                              .text = engines[i].name,
                              .on = engines[i].id == s.search});
  }
  add(kGeneral, std::move(search));
  PanelRow standard =
      Card(L"\uE774", L"Default browser",
           callbacks_.is_default_browser() ? L"Sill opens the links of other programs"
                                           : L"Another one opens the links of other programs");
  if (!callbacks_.is_default_browser()) {
    standard.buttons.push_back({.action = kMakeDefault, .text = L"Choose Sill"});
  }
  add(kGeneral, std::move(standard));
  if (!callbacks_.is_installed()) {
    PanelRow install = Card(L"\uE896", L"Install Sill",
                            L"In your programs and in the start menu. This copy stays as it is");
    install.buttons.push_back({.action = kInstall, .text = L"Install"});
    add(kGeneral, std::move(install));
  }
  add(kTabsCategory, Switch(kRestore, L"\uE777", L"Open the tabs of the last time",
                            L"Off, Sill starts with a blank tab", s.restore_session));

  const auto either = [&add](int action, const wchar_t* glyph, std::wstring text,
                             std::wstring detail, const wchar_t* first, const wchar_t* second,
                             bool is_second) {
    PanelRow row = Card(glyph, std::move(text), std::move(detail));
    row.choices = true;
    row.buttons.push_back({.action = action + kChoice, .text = first, .on = !is_second});
    row.buttons.push_back({.action = action + 2 * kChoice, .text = second, .on = is_second});
    add(kTabsCategory, std::move(row));
  };
  either(kNewTabPlace, L"\uE710", L"A new tab opens", L"The button, and Ctrl+T",
         L"Next to this one", L"At the end", s.new_tab_last);
  either(kLinkPlace, L"\uE71B", L"A link in a new tab opens", L"", L"Next to this one",
         L"At the end", s.link_last);
  either(kAfterClose, L"\uE711", L"Closing a tab goes to", L"", L"The one beside it",
         L"The last one used", s.close_to_last);
  add(kTabsCategory,
      Switch(kBookmarksOver, L"\uE734",
             s.look.tabs_top ? L"Bookmarks under the tabs" : L"Bookmarks over the tabs",
             L"They stay on their page either way", s.look.bookmarks));

  for (const ExtensionInfo& info : callbacks_.extensions()) {
    PanelRow row = Switch(kEnableExtension, L"\uEA86", info.manifest.name, FromUtf8(info.version),
                          info.enabled);
    row.icon_url = ExtensionIconKey(info.item.id);
    for (const ExtensionCommand& command : info.manifest.commands) {
      row.detail += L", " + FromUtf8(command.text);
    }
    if (!info.manifest.options.empty()) {
      row.buttons.push_back({.action = kOptionsExtension, .text = L"Options"});
    }
    row.buttons.push_back({.action = kRemoveExtension, .text = L"Remove"});
    out.push_back({.category = kExtensionsCategory,
                   .row = std::move(row),
                   .target = {.time = 0, .url = FromUtf8(info.item.id)}});
  }
  add(kExtensionsCategory,
      Card(L"\uE719", L"Find more",
           L"Open the page of one at chromewebstore.google.com or microsoftedge.microsoft.com, and "
           L"press the button that Sill shows over it"));

  add(kPasswordsCategory,
      Switch(kSavePasswords, L"\uE74E", L"Offer to keep passwords",
             L"On this PC only, protected by Windows for you", s.save_passwords));
  PanelRow csv =
      Card(L"\uE8B5", L"Import passwords", L"From the CSV file that another browser exports");
  csv.buttons.push_back({.action = kImportPasswords, .text = L"Choose"});
  add(kPasswordsCategory, std::move(csv));
  for (const Login& login : callbacks_.passwords().items()) {
    PanelRow row = Card(L"\uE774", DisplayHost(login.origin),
                        login.never ? std::wstring(L"Never kept") : login.user);
    row.icon_url = login.origin;
    if (!login.never) row.buttons.push_back({.action = kCopyPassword, .text = L"Copy password"});
    row.buttons.push_back(
        {.action = kRemovePassword, .text = login.never ? L"Ask again" : L"Remove"});
    // The user is after the origin, which has no line end.
    out.push_back(
        {.category = kPasswordsCategory,
         .row = std::move(row),
         .target = {.time = login.never ? 1 : 0, .url = login.origin + L'\n' + login.user}});
  }
  PanelRow address =
      Card(L"\uE779", L"Addresses",
           L"Offered in forms. While one is kept, the engine suggests nothing of its own");
  address.buttons.push_back({.action = kNewAddress, .text = L"Add"});
  add(kFormsCategory, std::move(address));
  PanelRow card = Card(L"\uE8C7", L"Cards",
                       L"Without their code. Windows Hello is asked before one is filled in");
  card.buttons.push_back({.action = kNewCard, .text = L"Add"});
  add(kFormsCategory, std::move(card));
  for (const FormEntry& entry : callbacks_.forms().items()) {
    PanelRow row = Card(entry.card ? L"\uE8C7" : L"\uE779", entry.Label(),
                        entry.card ? entry.Value("cc-exp") : entry.Value("address-level2"));
    // A card is not shown again, so it is only removed.
    if (!entry.card) row.buttons.push_back({.action = kEditForm, .text = L"Edit"});
    row.buttons.push_back({.action = kRemoveForm, .text = L"Remove"});
    out.push_back({.category = kFormsCategory,
                   .row = std::move(row),
                   .target = {.time = static_cast<int64_t>(entry.id), .url = {}}});
  }
  for (size_t i = 0; i < other_browsers_.size(); ++i) {
    PanelRow row = Card(L"\uE8B5", L"Import from " + other_browsers_[i],
                        L"Bookmarks, and the history of the last 90 days");
    row.buttons.push_back({.action = kImportBrowser, .text = L"Import"});
    out.push_back({.category = kGeneral,
                   .row = std::move(row),
                   .target = {.time = static_cast<int64_t>(i), .url = {}}});
  }

  const Spaces& spaces = callbacks_.spaces();
  const auto space_row = [&out](PanelRow row, uint32_t id) {
    out.push_back({.category = kSpacesCategory,
                   .row = std::move(row),
                   .target = {.time = static_cast<int64_t>(id), .url = {}}});
  };
  for (const Profile& profile : spaces.profiles()) {
    // What can be done with it stands beside its name, over the frame of its spaces.
    PanelRow head = Section(profile.name);
    head.buttons.push_back({.action = kNewSpace, .text = L"New space"});
    head.buttons.push_back({.action = kRenameProfile, .text = L"Rename"});
    if (profile.id != kFirstProfile) {
      head.buttons.push_back({.action = kDeleteProfile, .text = L"Delete"});
    }
    space_row(std::move(head), profile.id);
    const std::vector<Space> own = spaces.SpacesOf(profile.id);
    for (const Space& space : own) {
      const bool here = space.id == callbacks_.home_space();
      std::wstring detail = here ? L"Open now" : L"";
      if (space.apart) detail += here ? L", signed in apart" : L"Signed in apart";
      PanelRow one = Card(callbacks_.space_glyph(space), space.name, std::move(detail));
      if (!here) one.buttons.push_back({.action = kOpenSpace, .text = L"Open"});
      one.buttons.push_back({.action = kRenameSpace, .text = L"Rename"});
      if (own.size() > 1) one.buttons.push_back({.action = kDeleteSpace, .text = L"Delete"});
      space_row(std::move(one), space.id);
    }
  }
  space_row(Section({}), 0);
  PanelRow more =
      Card(L"\uE77B", L"New profile",
           L"With sign-ins, history and bookmarks of its own. A space is a set of its tabs");
  more.buttons.push_back({.action = kNewProfile, .text = L"Create"});
  space_row(std::move(more), 0);

  // Choices that are shown as they look.
  const auto pictures = [&add](int action, const wchar_t* glyph, std::wstring text,
                               std::wstring detail, std::vector<PanelButton> buttons) {
    PanelRow row = Card(glyph, std::move(text), std::move(detail));
    row.choices = true;
    for (size_t i = 0; i < buttons.size(); ++i) {
      buttons[i].action = action + kChoice * static_cast<int>(i + 1);
    }
    row.buttons = std::move(buttons);
    add(kAppearance, std::move(row));
  };
  const Appearance& look = s.look;
  pictures(kTheme, L"\uE793", L"Theme", L"Of Sill, and of the pages that have both",
           {{0, L"System", look.theme == ThemeChoice::kSystem, Picture::kThemeSystem},
            {0, L"Light", look.theme == ThemeChoice::kLight, Picture::kThemeLight},
            {0, L"Dark", look.theme == ThemeChoice::kDark, Picture::kThemeDark}});
  pictures(kPageCard, L"\uE7F4", L"The page as a card",
           L"A little room around the page, with round corners",
           {{0, L"As a card", look.card, Picture::kCard},
            {0, L"Edge to edge", !look.card, Picture::kEdgeToEdge}});
  pictures(kTabsPlace, L"\uE737", L"Tabs", L"Where they are",
           {{0, L"In a column", !look.tabs_top, Picture::kColumnLeft},
            {0, L"On top", look.tabs_top, Picture::kTabsTop}});
  if (!look.tabs_top) {
    pictures(kColumnSide, L"\uE89F", L"Column", L"At which side",
             {{0, L"Left", !look.column_right, Picture::kColumnLeft},
              {0, L"Right", look.column_right, Picture::kColumnRight}});
    pictures(kColumnWidth, L"\uE8A0", L"Width of the column", L"",
             {{0, L"Narrow", look.column_width == kColumnWidths[0], Picture::kNarrow},
              {0, L"Normal", look.column_width == kColumnWidths[1], Picture::kNormal},
              {0, L"Wide", look.column_width == kColumnWidths[2], Picture::kWide}});
  }
  add(kAppearance, Choices(kScale, L"\uE8E9", L"Size", L"Of the interface, not of the pages",
                           kScales, look.scale, Percent));
  add(kAppearance,
      Switch(kGlass, L"\uE81E", L"Glass",
             L"What is behind shows through: the windows, or only the wallpaper while Windows has "
             L"its transparency effects off",
             look.glass));
  add(kAppearance,
      Switch(kMotion, L"\uE7C5", L"Animations", L"Off when Windows has them off", look.motion));

  add(kBlockingCategory, Switch(kBlocking, L"\uEA18", L"Block ads and trackers",
                                L"Changes at the next start", s.blocking));
  add(kBlockingCategory,
      Switch(kStrict, L"\uE83D", L"Strict tracking prevention",
             L"Of the engine, for every site. Turn off if sign-ins or embeds fail", s.strict));
  if (s.blocking) {
    const std::string language = UserLanguage();
    const std::vector<const FilterList*> chosen = ChosenLists(s.lists, language);
    for (const FilterList& list : FilterLists()) {
      const bool on = std::ranges::find(chosen, &list) != chosen.end();
      // Regional lists of other languages only when asked for.
      if (IsRegional(list) && !on && !all_regions_ && !ForLanguage(list, language)) continue;
      out.push_back({.category = kBlockingCategory,
                     .row = Switch(kToggleList, IsRegional(list) ? L"\uE774" : L"\uE8FD", list.name,
                                   list.detail, on),
                     .target = {.time = 0, .url = FromUtf8(list.id), .download = 0}});
    }
    if (!all_regions_) {
      PanelRow row = Card(L"\uE774", L"Lists of other regions", L"For sites in other languages");
      row.buttons.push_back({.action = kAllRegions, .text = L"Show", .on = false});
      add(kBlockingCategory, std::move(row));
    }
    PanelRow mine =
        Card(L"\uE70F", L"My filters", L"Your own, in a file of text. They count once it is saved");
    mine.buttons.push_back({.action = kEditFilters, .text = L"Edit", .on = false});
    add(kBlockingCategory, std::move(mine));
    add(kBlockingCategory,
        Switch(kCountBlocked, L"\uE9D2", L"Count what is stopped",
               L"On each page, in the card of its site. Pages load about 15% slower",
               s.count_blocked));
    for (const std::wstring& site : callbacks_.allowed_sites()) {
      PanelRow row = Card(L"\uE774", site, L"Not blocked");
      row.buttons.push_back({.action = kBlockAgain, .text = L"Block again", .on = false});
      out.push_back({.category = kBlockingCategory,
                     .row = std::move(row),
                     .target = {.time = 0, .url = site, .download = 0}});
    }
  }

  add(kMemory, Choices(kBudget, L"\uE950", L"Discard idle pages above",
                       L"What all the pages may use together. Their tabs stay", kBudgets,
                       s.budget_mb, Megabytes));
  add(kMemory, Choices(kSuspend, L"\uE769", L"Suspend a hidden page after",
                       L"It keeps its place, and stops working", kMinutesToSuspend,
                       s.suspend_minutes, Minutes));
  add(kMemory, Choices(kDiscard, L"\uE708", L"Discard a hidden page after",
                       L"Its tab stays, and loads again when you come back", kMinutesToDiscard,
                       s.discard_minutes, Minutes));

  PanelRow folder =
      Card(L"\uE8B7", L"Save to", s.download_dir.empty() ? DownloadsFolder() : s.download_dir);
  if (!s.download_dir.empty()) {
    folder.buttons.push_back({.action = kFolderDefault, .text = L"Default", .on = false});
  }
  folder.buttons.push_back({.action = kFolder, .text = L"Change", .on = false});
  add(kDownloadsCategory, std::move(folder));
  add(kDownloadsCategory, Switch(kAsk, L"\uE9CE", L"Ask where to save each file",
                                 L"Off, files go to the folder above", s.ask_where));

  add(kPrivacy, Choices(kHistoryDays, L"\uE81C", L"Keep history for", L"On this PC only",
                        kDaysOfHistory, s.history_days, Days));
  const bool ask_history = asked_ == kClearHistory;
  PanelRow history = Card(L"\uE74D", L"Clear history",
                          ask_history ? L"Every visited page will be forgotten"
                                      : L"The list, and what the field suggests");
  history.buttons.push_back(
      {.action = kClearHistory, .text = ask_history ? L"Clear now" : L"Clear", .on = false});
  add(kPrivacy, std::move(history));
  const bool ask_data = asked_ == kClearData;
  PanelRow data = Card(
      L"\uE75C", L"Clear site data",
      ask_data ? L"You will be signed out of every site" : L"Cookies, cache and what sites stored");
  data.buttons.push_back(
      {.action = kClearData, .text = ask_data ? L"Clear now" : L"Clear", .on = false});
  add(kPrivacy, std::move(data));
  for (const SitePermission& one : callbacks_.permissions()) {
    PanelRow row = Card(L"\uE774", one.name + (one.allowed ? L" allowed" : L" blocked"),
                        DisplayHost(one.origin));
    row.buttons.push_back({.action = kForgetPermission, .text = L"Ask again", .on = false});
    out.push_back({.category = kPrivacy,
                   .row = std::move(row),
                   .target = {.time = static_cast<int64_t>(one.kind), .url = one.origin}});
  }

  add(kAbout, Card(L"\uE946", L"Sill " + FromUtf8(kSillVersion), L"MIT license"));
  if (const std::string next = callbacks_.ready_update(); !next.empty()) {
    add(kAbout, Card(L"\uE896", L"Sill " + FromUtf8(next) + L" is ready",
                     L"It is there when Sill opens the next time"));
  }
  struct Shortcut {
    const wchar_t* keys;
    const wchar_t* what;
  };
  constexpr Shortcut kShortcuts[] = {
      {L"Ctrl+T, Ctrl+W", L"New tab, close tab"},
      {L"Ctrl+Shift+T", L"Open the closed tab again"},
      {L"Ctrl+L", L"Address"},
      {L"Ctrl+Tab, Ctrl+Shift+Tab", L"Next tab, the one before"},
      {L"Ctrl+1 to Ctrl+8, Ctrl+9", L"Tab by its place, last tab"},
      {L"F5, Ctrl+R", L"Reload"},
      {L"Ctrl+F, F3", L"Find in the page, the next place"},
      {L"F12, Ctrl+Shift+I", L"Developer tools"},
      {L"Ctrl++, Ctrl+-, Ctrl+0", L"Larger, smaller, usual size"},
      {L"Ctrl+P", L"Print"},
      {L"Ctrl+S", L"Save the page"},
      {L"Ctrl+Shift+B", L"Blocking on this site"},
      {L"Ctrl+Shift+N", L"Private tabs, or no longer"},
      {L"Ctrl+Shift+1 to Ctrl+Shift+9", L"Space by its place"},
      {L"Ctrl+D", L"Bookmark the page, or no longer"},
      {L"Ctrl+Shift+O", L"Bookmarks"},
      {L"Ctrl+H", L"History"},
      {L"Ctrl+J", L"Downloads"},
      {L"Ctrl+,", L"Settings"},
  };
  for (const Shortcut& shortcut : kShortcuts) {
    add(kKeyboard, Card(L"\uE765", shortcut.what, shortcut.keys));
  }
  constexpr Shortcut kMouse[] = {
      {L"Middle button on a tab", L"Close it"},
      {L"Middle button on a link or a bookmark", L"Open it behind"},
      {L"Drag a tab or a bookmark", L"Change its place"},
  };
  for (const Shortcut& use : kMouse) add(kKeyboard, Card(L"\uE962", use.what, use.keys));
  return out;
}

void Pages::Say(std::wstring note) {
  note_ = std::move(note);
  if (page_ == InternalPage::kSettings) Refresh(false);
}

size_t Pages::ImportBookmarks(const std::vector<ImportedBookmark>& bookmarks) {
  Bookmarks changed = bookmarks_;
  size_t count = 0;
  for (const ImportedBookmark& one : bookmarks) {
    count += changed.Add(one.page, Bookmarks::FolderName(one.folder)) ? 1 : 0;
  }
  return count > 0 && SaveBookmarks(std::move(changed)) ? count : 0;
}

void Pages::ImportHistory(std::vector<Visit> visits) {
  auto all = ReadHistory();
  if (!all || history_path_.empty() || settings_.history_days == 0) return;
  std::erase_if(visits, [](const Visit& visit) { return !IsWorthKeeping(visit.url); });
  // Twice the same import adds nothing.
  std::set<std::pair<int64_t, std::wstring>> known;
  for (const Visit& visit : *all) known.emplace(visit.time, visit.url);
  for (Visit& visit : visits) {
    if (known.emplace(visit.time, visit.url).second) all->push_back(std::move(visit));
  }
  std::ranges::stable_sort(*all, {}, &Visit::time);
  WriteHistory(*all);
  callbacks_.history_changed();
}

void Pages::OpenExtensions() {
  category_ = kExtensionsCategory;
  callbacks_.open_settings();
  if (page_ == InternalPage::kSettings) Refresh(true);
}

void Pages::OpenSpaces() {
  category_ = kSpacesCategory;
  callbacks_.open_settings();
  if (page_ == InternalPage::kSettings) Refresh(true);
}

void Pages::OnPermissionsChanged() {
  if (page_ == InternalPage::kSettings) Refresh(false);
}

void Pages::ShowSettings(bool fresh) {
  PanelPage page;
  page.nav_title = TitleOf(page_);
  page.search = L"Find a setting";
  page.title = query_.empty() ? kCategories[category_].name : L"Found";
  page.glyph = query_.empty() ? kCategories[category_].glyph : L"\uE721";
  for (int i = 0; i < static_cast<int>(std::size(kCategories)); ++i) {
    page.nav.push_back({.action = kCategory + i,
                        .glyph = kCategories[i].glyph,
                        .text = kCategories[i].name,
                        .on = query_.empty() && i == category_,
                        .apart = i == kBlockingCategory || i == kAbout});
  }
  std::vector<Target> targets;
  if (!note_.empty()) {
    page.rows.push_back(Note(note_));
    targets.emplace_back();
  }
  const std::wstring wanted = LowerCase(query_);
  int section = -1;
  for (Setting& setting : AllSettings()) {
    if (query_.empty()) {
      if (setting.category != category_) continue;
    } else {
      if (setting.row.kind == PanelRow::Kind::kSection && setting.row.buttons.empty()) continue;
      const std::wstring name = kCategories[setting.category].name;
      const std::wstring text =
          LowerCase(setting.row.text + L' ' + setting.row.detail + L' ' + name);
      if (text.find(wanted) == std::wstring::npos) continue;
      if (section != setting.category) {
        section = setting.category;
        page.rows.push_back(Section(name));
        targets.emplace_back();
      }
    }
    page.rows.push_back(std::move(setting.row));
    targets.push_back(std::move(setting.target));
  }
  if (page.rows.empty()) page.rows.push_back(Note(L"Nothing matches."));
  targets.resize(page.rows.size());
  targets_ = std::move(targets);
  callbacks_.show(std::move(page), fresh);
}

void Pages::OnSettingsAction(const Target& target, int action) {
  note_.clear();
  Settings& s = settings_;
  const Settings before = s;
  const size_t choice = static_cast<size_t>(action / kChoice) - 1;  // where there is one
  switch (action % kChoice) {
    case kBlocking:
      s.blocking = !s.blocking;
      break;
    case kBlockAgain:
      callbacks_.block_again(target.url);
      break;
    case kToggleList:
      s.lists = ToggleList(s.lists, UserLanguage(), ToUtf8(target.url));
      break;
    case kAllRegions:
      all_regions_ = true;
      break;
    case kEditFilters:
      callbacks_.edit_filters();
      break;
    case kCountBlocked:
      s.count_blocked = !s.count_blocked;
      break;
    case kRemoveExtension:
    case kOptionsExtension:
    case kEnableExtension: {
      // As it is: the list may change with it.
      const std::vector<ExtensionInfo> all = callbacks_.extensions();
      const auto found = std::ranges::find_if(all, [&target](const ExtensionInfo& info) {
        return FromUtf8(info.item.id) == target.url;
      });
      if (found == all.end()) return;
      if (action == kRemoveExtension) callbacks_.remove_extension(*found);
      if (action == kOptionsExtension) {
        callbacks_.open(L"chrome-extension://" + target.url + L"/" +
                        FromUtf8(found->manifest.options));
      }
      if (action == kEnableExtension) callbacks_.enable_extension(*found, !found->enabled);
      return;
    }
    case kMakeDefault:
      callbacks_.make_default_browser();
      break;
    case kInstall:
      callbacks_.install();
      return;
    case kCopyPassword:
    case kRemovePassword: {
      const std::vector<Login> all = callbacks_.passwords().items();
      for (const Login& login : all) {
        if (login.origin + L'\n' + login.user != target.url || login.never != (target.time != 0)) {
          continue;
        }
        action == kCopyPassword ? callbacks_.copy_password(login)
                                : callbacks_.remove_password(login);
        break;
      }
      break;
    }
    case kNewAddress:
    case kNewCard:
      callbacks_.edit_form(action == kNewCard, 0);
      return;
    case kEditForm:
      callbacks_.edit_form(false, static_cast<uint32_t>(target.time));
      return;
    case kRemoveForm:
      callbacks_.remove_form(static_cast<uint32_t>(target.time));
      break;
    case kImportPasswords:
      callbacks_.import_passwords();
      return;
    case kImportBrowser:
      callbacks_.import_browser(static_cast<size_t>(target.time));
      return;
    case kSavePasswords:
      s.save_passwords = !s.save_passwords;
      break;
    case kOpenSpace:
      callbacks_.space_action(SpaceAction::kOpen, static_cast<uint32_t>(target.time));
      return;
    case kRenameSpace:
      callbacks_.space_action(SpaceAction::kRename, static_cast<uint32_t>(target.time));
      return;
    case kDeleteSpace:
      callbacks_.space_action(SpaceAction::kDelete, static_cast<uint32_t>(target.time));
      return;
    case kNewSpace:
      callbacks_.space_action(SpaceAction::kNew, static_cast<uint32_t>(target.time));
      return;
    case kRenameProfile:
      callbacks_.space_action(SpaceAction::kRenameProfile, static_cast<uint32_t>(target.time));
      return;
    case kDeleteProfile:
      callbacks_.space_action(SpaceAction::kDeleteProfile, static_cast<uint32_t>(target.time));
      return;
    case kNewProfile:
      callbacks_.space_action(SpaceAction::kNewProfile, 0);
      return;
    case kForgetPermission:
      for (const SitePermission& one : callbacks_.permissions()) {
        if (one.origin == target.url && static_cast<int64_t>(one.kind) == target.time) {
          callbacks_.forget_permission(one);
        }
      }
      break;
    case kStrict:
      s.strict = !s.strict;
      break;
    case kBudget:
      if (choice < std::size(kBudgets)) s.budget_mb = kBudgets[choice];
      break;
    case kSuspend:
      if (choice < std::size(kMinutesToSuspend)) s.suspend_minutes = kMinutesToSuspend[choice];
      break;
    case kDiscard:
      if (choice < std::size(kMinutesToDiscard)) s.discard_minutes = kMinutesToDiscard[choice];
      break;
    case kSearch:
      if (choice < SearchEngines().size()) s.search = SearchEngines()[choice].id;
      break;
    case kRestore:
      s.restore_session = !s.restore_session;
      break;
    case kFolder:
      // The picker may answer later: what follows the switch is done there.
      PickFolder(callbacks_.window(), s.download_dir.empty() ? DownloadsFolder() : s.download_dir,
                 [this, alive = std::weak_ptr<int>(alive_)](std::optional<std::wstring> folder) {
                   if (alive.expired()) return;
                   if (folder && *folder != settings_.download_dir) {
                     settings_.download_dir = *folder;
                     callbacks_.settings_changed();
                   }
                   Refresh(false);
                 });
      return;
    case kFolderDefault:
      s.download_dir.clear();
      break;
    case kAsk:
      s.ask_where = !s.ask_where;
      break;
    case kHistoryDays:
      if (choice < std::size(kDaysOfHistory)) s.history_days = kDaysOfHistory[choice];
      break;
    case kTheme:
      if (choice <= 2) s.look.theme = static_cast<ThemeChoice>(choice);
      break;
    case kPageCard:
      s.look.card = choice == 0;
      break;
    case kTabsPlace:
      s.look.tabs_top = choice == 1;
      break;
    case kColumnSide:
      s.look.column_right = choice == 1;
      break;
    case kColumnWidth:
      if (choice < std::size(kColumnWidths)) s.look.column_width = kColumnWidths[choice];
      break;
    case kScale:
      if (choice < std::size(kScales)) s.look.scale = kScales[choice];
      break;
    case kGlass:
      s.look.glass = !s.look.glass;
      break;
    case kMotion:
      s.look.motion = !s.look.motion;
      break;
    case kNewTabPlace:
      s.new_tab_last = choice == 1;
      break;
    case kLinkPlace:
      s.link_last = choice == 1;
      break;
    case kAfterClose:
      s.close_to_last = choice == 1;
      break;
    case kBookmarksOver:
      s.look.bookmarks = !s.look.bookmarks;
      break;
    case kClearHistory:
      if (Confirm(action)) {
        WriteHistory({});
        callbacks_.history_changed();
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
