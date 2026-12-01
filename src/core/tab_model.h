// The list of tabs. Pure data: a tab exists whether or not an engine view backs it.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sill {

using TabId = uint32_t;
inline constexpr TabId kNoTab = 0;

struct Tab {
  TabId id = kNoTab;
  std::wstring url;  // empty for a blank tab
  std::wstring title;
  double scroll_y = 0;  // restored when a discarded page comes back
  uint64_t last_used_ms = 0;
  uint64_t turn = 0;  // the higher, the later it was in front; 0 for never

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

  explicit TabModel(Clock clock) : clock_(std::move(clock)) {}
  TabModel(const TabModel&) = delete;
  TabModel& operator=(const TabModel&) = delete;

  void AddObserver(TabModelObserver* observer) { observers_.push_back(observer); }

  // Where closing the active tab leads: to the last one that was in front, or to its neighbour.
  void SetCloseToLast(bool on) { close_to_last_ = on; }

  void Restore(std::vector<Tab> tabs, size_t active);
  // Next to the active tab, or after all of them.
  TabId Add(std::wstring url, bool activate, bool at_end = false);
  void Close(TabId id);
  void Select(TabId id);
  void SelectIndex(size_t index);
  void SelectOffset(int offset);  // wraps around
  void Move(TabId id, size_t index);
  bool ReopenClosed();

  void SetUrl(TabId id, std::wstring url);
  void SetTitle(TabId id, std::wstring title);
  void SetScroll(TabId id, double y);

  const std::vector<Tab>& tabs() const { return tabs_; }
  size_t active_index() const { return active_; }
  TabId active_id() const { return tabs_.empty() ? kNoTab : tabs_[active_].id; }
  const Tab* Find(TabId id) const;

 private:
  Tab* FindMutable(TabId id);
  size_t IndexOf(TabId id) const;  // tabs_.size() when missing
  void Activate(size_t index, TabId previous);
  void NotifyChanged();

  Clock clock_;
  std::vector<Tab> tabs_;
  std::vector<std::wstring> closed_;
  std::vector<TabModelObserver*> observers_;
  size_t active_ = 0;
  uint64_t turn_ = 0;
  bool close_to_last_ = false;
  TabId next_id_ = 1;
};

}  // namespace sill
