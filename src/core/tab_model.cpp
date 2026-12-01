#include "core/tab_model.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

constexpr size_t kMaxClosed = 50;

}  // namespace

void TabModel::Restore(std::vector<Tab> tabs, size_t active) {
  tabs_ = std::move(tabs);
  if (tabs_.empty()) tabs_.emplace_back();
  for (Tab& tab : tabs_) {
    tab.id = next_id_++;
    tab.last_used_ms = clock_();
  }
  Activate(std::min(active, tabs_.size() - 1), kNoTab);
}

TabId TabModel::Add(std::wstring url, bool activate, bool at_end) {
  const TabId previous = active_id();
  Tab tab;
  tab.id = next_id_++;
  tab.url = std::move(url);
  tab.last_used_ms = clock_();
  const TabId id = tab.id;
  const size_t index = at_end || tabs_.empty() ? tabs_.size() : active_ + 1;
  tabs_.insert(tabs_.begin() + static_cast<ptrdiff_t>(index), std::move(tab));
  if (activate || previous == kNoTab) {
    Activate(index, previous);
  } else {
    NotifyChanged();
  }
  return id;
}

void TabModel::Close(TabId id) {
  const size_t index = IndexOf(id);
  if (index == tabs_.size()) return;
  for (TabModelObserver* o : observers_) o->OnTabClosing(id);
  if (!tabs_[index].IsBlank()) {
    closed_.push_back(std::move(tabs_[index].url));
    if (closed_.size() > kMaxClosed) closed_.erase(closed_.begin());
  }
  const bool was_active = index == active_;
  tabs_.erase(tabs_.begin() + static_cast<ptrdiff_t>(index));
  if (tabs_.empty()) {
    active_ = 0;
    Add({}, true);
    return;
  }
  if (index < active_ || active_ == tabs_.size()) --active_;
  if (was_active) {
    size_t next = active_;
    for (size_t i = 0; close_to_last_ && i < tabs_.size(); ++i) {
      if (tabs_[i].turn > tabs_[next].turn) next = i;
    }
    Activate(next, kNoTab);
  } else {
    NotifyChanged();
  }
}

void TabModel::Select(TabId id) {
  const size_t index = IndexOf(id);
  if (index == tabs_.size() || index == active_) return;
  Activate(index, active_id());
}

void TabModel::SelectIndex(size_t index) {
  if (index < tabs_.size()) Select(tabs_[index].id);
}

void TabModel::SelectOffset(int offset) {
  const auto n = static_cast<ptrdiff_t>(tabs_.size());
  if (n == 0) return;
  SelectIndex(static_cast<size_t>(((static_cast<ptrdiff_t>(active_) + offset) % n + n) % n));
}

void TabModel::Move(TabId id, size_t index) {
  const size_t from = IndexOf(id);
  if (from == tabs_.size() || index >= tabs_.size() || from == index) return;
  const TabId active = active_id();
  const auto begin = tabs_.begin();
  const auto at = [begin](size_t i) { return begin + static_cast<ptrdiff_t>(i); };
  if (from < index) {
    std::rotate(at(from), at(from + 1), at(index + 1));
  } else {
    std::rotate(at(index), at(from), at(from + 1));
  }
  active_ = IndexOf(active);
  NotifyChanged();
}

bool TabModel::ReopenClosed() {
  if (closed_.empty()) return false;
  std::wstring url = std::move(closed_.back());
  closed_.pop_back();
  Add(std::move(url), true);
  return true;
}

void TabModel::SetUrl(TabId id, std::wstring url) {
  Tab* tab = FindMutable(id);
  if (!tab || tab->url == url) return;
  tab->url = std::move(url);
  NotifyChanged();
}

void TabModel::SetTitle(TabId id, std::wstring title) {
  Tab* tab = FindMutable(id);
  if (!tab || tab->title == title) return;
  tab->title = std::move(title);
  NotifyChanged();
}

void TabModel::SetScroll(TabId id, double y) {
  if (Tab* tab = FindMutable(id)) tab->scroll_y = y;
}

const Tab* TabModel::Find(TabId id) const {
  const size_t index = IndexOf(id);
  return index == tabs_.size() ? nullptr : &tabs_[index];
}

Tab* TabModel::FindMutable(TabId id) {
  const size_t index = IndexOf(id);
  return index == tabs_.size() ? nullptr : &tabs_[index];
}

size_t TabModel::IndexOf(TabId id) const {
  const auto it = std::ranges::find(tabs_, id, &Tab::id);
  return static_cast<size_t>(it - tabs_.begin());
}

void TabModel::Activate(size_t index, TabId previous) {
  if (Tab* tab = FindMutable(previous)) tab->last_used_ms = clock_();
  active_ = index;
  tabs_[index].last_used_ms = clock_();
  tabs_[index].turn = ++turn_;
  const TabId current = tabs_[index].id;
  for (TabModelObserver* o : observers_) o->OnActiveTabChanged(previous, current);
  NotifyChanged();
}

void TabModel::NotifyChanged() {
  for (TabModelObserver* o : observers_) o->OnTabsChanged();
}

}  // namespace sill
