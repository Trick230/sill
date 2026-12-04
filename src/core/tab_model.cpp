#include "core/tab_model.h"

#include <algorithm>
#include <utility>

namespace sill {
namespace {

constexpr size_t kMaxClosed = 50;

}  // namespace

void TabModel::Restore(std::vector<Tab> tabs, size_t active, SpaceId space) {
  space_ = space;
  tabs_ = std::move(tabs);
  Prepare(tabs_);
  Activate(std::min(active, tabs_.size() - 1), kNoTab);
}

void TabModel::Prepare(std::vector<Tab>& tabs) {
  if (tabs.empty()) tabs.emplace_back();
  for (Tab& tab : tabs) {
    tab.id = NextId();
    tab.last_used_ms = clock_();
  }
}

void TabModel::RestoreSpace(SpaceId space, std::vector<Tab> tabs, size_t active) {
  if (space == space_) return;
  Prepare(tabs);
  active = std::min(active, tabs.size() - 1);
  away_[space] = {.tabs = std::move(tabs), .active = active, .closed = {}};
}

void TabModel::SwitchSpace(SpaceId space) {
  if (space == space_) return;
  const TabId previous = active_id();
  away_[space_] = {.tabs = std::move(tabs_), .active = active_, .closed = std::move(closed_)};
  Away coming;
  if (auto found = away_.extract(space); !found.empty()) coming = std::move(found.mapped());
  if (coming.tabs.empty()) Prepare(coming.tabs);
  tabs_ = std::move(coming.tabs);
  closed_ = std::move(coming.closed);
  space_ = space;
  Activate(coming.active, previous);
}

TabModel::Space TabModel::TakeSpace(SpaceId space) {
  auto found = away_.extract(space);
  if (found.empty()) return {};
  Space taken = std::move(found.mapped());
  NotifyChanged();
  return taken;
}

void TabModel::PutSpace(SpaceId space, Space taken) {
  if (TabsOf(space)) return;
  if (taken.tabs.empty()) Prepare(taken.tabs);
  // Later than any of them comes what is chosen next.
  for (const Tab& tab : taken.tabs) turn_ = std::max(turn_, tab.turn);
  away_[space] = std::move(taken);
}

void TabModel::Enter(SpaceId space) {
  Space coming;
  if (auto found = away_.extract(space); !found.empty()) coming = std::move(found.mapped());
  if (coming.tabs.empty()) Prepare(coming.tabs);
  tabs_ = std::move(coming.tabs);
  closed_ = std::move(coming.closed);
  space_ = space;
  Activate(std::min(coming.active, tabs_.size() - 1), kNoTab);
}

void TabModel::RemoveSpace(SpaceId space) {
  const auto it = away_.find(space);
  if (it == away_.end()) return;
  for (const Tab& tab : it->second.tabs) {
    for (TabModelObserver* o : observers_) o->OnTabClosing(tab.id);
  }
  away_.erase(it);
  NotifyChanged();
}

SpaceId TabModel::SpaceOf(TabId id) const {
  if (IsHere(id)) return space_;
  for (const auto& [space, away] : away_) {
    if (std::ranges::find(away.tabs, id, &Tab::id) != away.tabs.end()) return space;
  }
  return 0;
}

const std::vector<Tab>* TabModel::TabsOf(SpaceId space) const {
  if (space == space_ && !tabs_.empty()) return &tabs_;
  const auto it = away_.find(space);
  return it == away_.end() ? nullptr : &it->second.tabs;
}

size_t TabModel::ActiveIndexOf(SpaceId space) const {
  if (space == space_) return active_;
  const auto it = away_.find(space);
  return it == away_.end() ? 0 : it->second.active;
}

void TabModel::CloseAway(TabId id) {
  for (auto& [space, away] : away_) {
    const auto it = std::ranges::find(away.tabs, id, &Tab::id);
    if (it == away.tabs.end()) continue;
    for (TabModelObserver* o : observers_) o->OnTabClosing(id);
    if (!it->IsBlank()) {
      away.closed.push_back(std::move(it->url));
      if (away.closed.size() > kMaxClosed) away.closed.erase(away.closed.begin());
    }
    const auto index = static_cast<size_t>(it - away.tabs.begin());
    away.tabs.erase(it);
    if (away.tabs.empty()) Prepare(away.tabs);
    if (index < away.active || away.active == away.tabs.size()) {
      away.active -= std::min<size_t>(away.active, 1);
    }
    NotifyChanged();
    return;
  }
}

TabId TabModel::Add(std::wstring url, bool activate, bool at_end) {
  const TabId previous = active_id();
  Tab tab;
  tab.id = NextId();
  tab.url = std::move(url);
  tab.last_used_ms = clock_();
  const TabId id = tab.id;
  const size_t index =
      at_end || tabs_.empty() ? tabs_.size() : std::max(active_ + 1, PinnedCount());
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
  if (index == tabs_.size()) {
    CloseAway(id);
    return;
  }
  for (TabModelObserver* o : observers_) o->OnTabClosing(id);
  if (!tabs_[index].IsBlank()) {
    closed_.push_back(std::move(tabs_[index].url));
    if (closed_.size() > kMaxClosed) closed_.erase(closed_.begin());
  }
  const bool was_active = index == active_;
  tabs_.erase(tabs_.begin() + static_cast<ptrdiff_t>(index));
  if (tabs_.empty()) {
    active_ = 0;
    emptied_ = true;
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
  if (from == tabs_.size() || index >= tabs_.size()) return;
  // Those that are pinned stay before the others.
  const size_t pinned = PinnedCount();
  index = tabs_[from].pinned ? std::min(index, pinned - 1) : std::max(index, pinned);
  if (from == index) return;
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

size_t TabModel::PinnedCount() const {
  return static_cast<size_t>(std::ranges::count_if(tabs_, &Tab::pinned));
}

void TabModel::Pin(TabId id, bool pinned) {
  const size_t index = IndexOf(id);
  if (index == tabs_.size() || tabs_[index].pinned == pinned || tabs_[index].IsBlank()) return;
  // To the border of the two, from either side.
  const size_t border = PinnedCount() - (pinned ? 0 : 1);
  tabs_[index].pinned = pinned;
  if (index == border) {
    NotifyChanged();
  } else {
    const TabId active = active_id();
    const auto at = [this](size_t i) { return tabs_.begin() + static_cast<ptrdiff_t>(i); };
    if (index < border) {
      std::rotate(at(index), at(index + 1), at(border + 1));
    } else {
      std::rotate(at(border), at(index), at(index + 1));
    }
    active_ = IndexOf(active);
    NotifyChanged();
  }
}

void TabModel::SetMuted(TabId id, bool muted) {
  Tab* tab = FindMutable(id);
  if (!tab || tab->muted == muted) return;
  tab->muted = muted;
  NotifyChanged();
}

void TabModel::SetSounding(TabId id, bool sounding) {
  Tab* tab = FindMutable(id);
  if (!tab || tab->sounding == sounding) return;
  tab->sounding = sounding;
  NotifyChanged();
}

void TabModel::Join(TabId id, TabId opener) {
  const Tab* from = Find(opener);
  if (from && !from->pinned) SetGroup(id, from->group);
}

void TabModel::SetGroup(TabId id, int group) {
  const size_t index = IndexOf(id);
  if (index == tabs_.size() || group < 0 || group >= kGroups || tabs_[index].group == group) return;
  tabs_[index].group = group;
  if (group != 0 && !tabs_[index].pinned) {
    // After the last of them.
    for (size_t i = tabs_.size(); i-- > 0;) {
      if (i != index && !tabs_[i].pinned && tabs_[i].group == group) {
        Move(id, i < index ? i + 1 : i);
        break;
      }
    }
  }
  NotifyChanged();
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
  if (const size_t index = IndexOf(id); index != tabs_.size()) return &tabs_[index];
  for (const auto& [space, away] : away_) {
    const auto it = std::ranges::find(away.tabs, id, &Tab::id);
    if (it != away.tabs.end()) return &*it;
  }
  return nullptr;
}

Tab* TabModel::FindMutable(TabId id) { return const_cast<Tab*>(std::as_const(*this).Find(id)); }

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
