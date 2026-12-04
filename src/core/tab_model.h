// The list of tabs. Pure data: a tab exists whether or not an engine view backs it.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/spaces.h"

namespace sill {

using TabId = uint32_t;
inline constexpr TabId kNoTab = 0;

struct Tab {
  TabId id = kNoTab;
  std::wstring url;  // empty for a blank tab
  std::wstring title;
  double scroll_y = 0;  // restored when a discarded page comes back
  uint64_t last_used_ms = 0;
  bool pinned = false;  // with the others, before those that are not, and not closed by accident
  bool muted = false;
  bool sounding = false;  // now
  int group = 0;          // 0 for none, or one of the colours
  uint64_t turn = 0;      // the higher, the later it was in front; 0 for never

  bool IsBlank() const { return url.empty(); }
};

class TabModelObserver {
 public:
  virtual void OnTabsChanged() = 0;  // anything the list shows
  virtual void OnActiveTabChanged(TabId previous, TabId current) = 0;
  virtual void OnTabClosing(TabId id) = 0;

 protected:
  ~TabModelObserver() = default;
};

// Holds at least one tab once Restore or Add has run.
class TabModel {
 public:
  using Clock = std::function<uint64_t()>;

  // `ids` is the number of the next tab, when several models share it.
  explicit TabModel(Clock clock, TabId* ids = nullptr) : clock_(std::move(clock)), ids_(ids) {}
  TabModel(const TabModel&) = delete;
  TabModel& operator=(const TabModel&) = delete;

  void AddObserver(TabModelObserver* observer) { observers_.push_back(observer); }

  // Where closing the active tab leads: to the last one that was in front, or to its neighbour.
  void SetCloseToLast(bool on) { close_to_last_ = on; }
  // True once after the last tab of the space in front was closed, and a blank one took its place.
  bool TakeEmptied() { return std::exchange(emptied_, false); }

  void Restore(std::vector<Tab> tabs, size_t active, SpaceId space = kFirstSpace);
  // The tabs of a space that is not in front.
  void RestoreSpace(SpaceId space, std::vector<Tab> tabs, size_t active);
  // Another set of tabs comes in front; a space that has none yet gets a blank one.
  void SwitchSpace(SpaceId space);
  // One that is not in front, as it goes to another model. No tab is told to close.
  struct Space {
    std::vector<Tab> tabs;
    size_t active = 0;
    std::vector<std::wstring> closed;
  };
  Space TakeSpace(SpaceId space);
  void PutSpace(SpaceId space, Space taken);
  void Enter(SpaceId space);        // the first that comes in front, after PutSpace
  void RemoveSpace(SpaceId space);  // with its tabs, unless it is in front
  SpaceId space() const { return space_; }
  SpaceId SpaceOf(TabId id) const;  // 0 when there is no such tab
  bool IsHere(TabId id) const { return IndexOf(id) != tabs_.size(); }
  const std::vector<Tab>* TabsOf(SpaceId space) const;  // null for a space with none yet
  size_t ActiveIndexOf(SpaceId space) const;
  // Next to the active tab, or after all of them.
  TabId Add(std::wstring url, bool activate, bool at_end = false);
  void Close(TabId id);
  void Select(TabId id);
  void SelectIndex(size_t index);
  void SelectOffset(int offset);  // wraps around
  void Move(TabId id, size_t index);
  bool ReopenClosed();

  void Pin(TabId id, bool pinned);
  void SetMuted(TabId id, bool muted);
  void SetSounding(TabId id, bool sounding);
  void SetGroup(TabId id, int group);  // next to the others of it
  // That another opened: it is of its group.
  void Join(TabId id, TabId opener);
  static constexpr int kGroups = 6;
  void SetUrl(TabId id, std::wstring url);
  void SetTitle(TabId id, std::wstring title);
  void SetScroll(TabId id, double y);

  const std::vector<Tab>& tabs() const { return tabs_; }
  size_t active_index() const { return active_; }
  TabId active_id() const { return tabs_.empty() ? kNoTab : tabs_[active_].id; }
  const Tab* Find(TabId id) const;  // in any space

 private:
  using Away = Space;
  TabId NextId() { return ids_ ? (*ids_)++ : next_id_++; }
  void CloseAway(TabId id);
  void Prepare(std::vector<Tab>& tabs);
  Tab* FindMutable(TabId id);
  size_t PinnedCount() const;
  size_t IndexOf(TabId id) const;  // tabs_.size() when missing
  void Activate(size_t index, TabId previous);
  void NotifyChanged();

  Clock clock_;
  std::vector<Tab> tabs_;
  std::vector<std::wstring> closed_;
  std::map<SpaceId, Away> away_;
  SpaceId space_ = kFirstSpace;
  std::vector<TabModelObserver*> observers_;
  size_t active_ = 0;
  uint64_t turn_ = 0;
  bool close_to_last_ = false;
  bool emptied_ = false;
  TabId next_id_ = 1;
  TabId* ids_ = nullptr;  // in place of it
};

}  // namespace sill
