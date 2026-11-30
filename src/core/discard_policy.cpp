#include "core/discard_policy.h"

namespace sill {

DiscardDecision DecideDiscard(std::span<const PageState> pages, const DiscardLimits& limits,
                              uint64_t commit_mb, bool low_memory, uint64_t now_ms) {
  DiscardDecision decision;
  const bool over_budget = commit_mb > limits.budget_mb;
  const PageState* oldest = nullptr;
  for (const PageState& page : pages) {
    if (page.visible || page.busy) continue;
    const uint64_t idle = now_ms > page.last_used_ms ? now_ms - page.last_used_ms : 0;
    const bool discardable = low_memory || idle >= limits.discard_after_ms ||
                             (over_budget && idle >= limits.budget_grace_ms);
    if (discardable && (!oldest || page.last_used_ms < oldest->last_used_ms)) oldest = &page;
    if (!page.suspended && idle >= limits.suspend_after_ms) decision.suspend.push_back(page.id);
  }
  if (oldest) {
    decision.discard = oldest->id;
    std::erase(decision.suspend, oldest->id);
  }
  return decision;
}

}  // namespace sill
