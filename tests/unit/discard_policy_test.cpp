#include "core/discard_policy.h"

#include "test.h"

using namespace sill;

namespace {

constexpr uint64_t kNow = 10'000'000;

PageState Page(TabId id, uint64_t idle_ms) {
  PageState page;
  page.id = id;
  page.last_used_ms = kNow - idle_ms;
  return page;
}

}  // namespace

TEST(NothingHappensUnderBudget) {
  const PageState pages[] = {Page(1, 1'000), Page(2, 5'000)};
  const auto d = DecideDiscard(pages, {}, 100, false, kNow);
  CHECK(!d.discard);
  CHECK(d.suspend.empty());
}

TEST(OverBudgetDiscardsOldest) {
  const PageState pages[] = {Page(1, 100'000), Page(2, 200'000), Page(3, 1'000)};
  const auto d = DecideDiscard(pages, {}, 2'000, false, kNow);
  CHECK(d.discard == 2u);
  CHECK(d.suspend == std::vector<TabId>{1});
}

TEST(OverBudgetSparesRecentPages) {
  const PageState pages[] = {Page(1, 10'000)};
  CHECK(!DecideDiscard(pages, {}, 2'000, false, kNow).discard);
  CHECK(DecideDiscard(pages, {}, 0, true, kNow).discard == 1u);
}

TEST(VisibleAndBusyPagesAreNeverTouched) {
  PageState visible = Page(1, 9'000'000);
  visible.visible = true;
  PageState busy = Page(2, 9'000'000);
  busy.busy = true;
  const PageState pages[] = {visible, busy};
  const auto d = DecideDiscard(pages, {}, 9'000, true, kNow);
  CHECK(!d.discard);
  CHECK(d.suspend.empty());
}

TEST(IdlePagesAreDiscardedUnderBudget) {
  const PageState pages[] = {Page(1, 31 * 60'000)};
  CHECK(DecideDiscard(pages, {}, 0, false, kNow).discard == 1u);
}
