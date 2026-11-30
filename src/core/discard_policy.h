// Decides which background pages give their memory back.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/tab_model.h"

namespace sill {

struct DiscardLimits {
  uint64_t budget_mb = 1000;                // engine commit that triggers discarding
  uint64_t budget_grace_ms = 60'000;        // pages used this recently are spared by the budget
  uint64_t suspend_after_ms = 60'000;       // hidden this long: scripts stop
  uint64_t discard_after_ms = 30 * 60'000;  // hidden this long: the page goes away
};

struct PageState {
  TabId id = kNoTab;
  uint64_t last_used_ms = 0;
  bool visible = false;
  bool suspended = false;
  bool busy = false;  // audio, capture, download or a page that cannot be reloaded
};

struct DiscardDecision {
  std::vector<TabId> suspend;
  std::optional<TabId> discard;  // one at a time, least recently used first
};

DiscardDecision DecideDiscard(std::span<const PageState> pages, const DiscardLimits& limits,
                              uint64_t commit_mb, bool low_memory, uint64_t now_ms);

}  // namespace sill
