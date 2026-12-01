#include "core/tab_model.h"

#include "test.h"

using namespace sill;

namespace {

struct Recorder : TabModelObserver {
  void OnTabsChanged() override { ++changes; }
  void OnActiveTabChanged(TabId, TabId now) override { current = now; }
  void OnTabClosing(TabId id) override { closing = id; }
  int changes = 0;
  TabId current = kNoTab;
  TabId closing = kNoTab;
};

uint64_t FixedClock() { return 1; }

}  // namespace

TEST(RestoreKeepsAtLeastOneTab) {
  TabModel model(FixedClock);
  model.Restore({}, 7);
  CHECK(model.tabs().size() == 1);
  CHECK(model.tabs()[0].IsBlank());
}

TEST(AddOpensNextToActive) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId a = model.Add(L"a", true);
  model.Add(L"b", true);
  model.Select(a);
  const TabId c = model.Add(L"c", false);
  CHECK(model.active_id() == a);
  CHECK(model.tabs()[model.active_index() + 1].id == c);
}

TEST(AddAtEndOpensLast) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId first = model.active_id();
  model.Add(L"a", true);
  model.Select(first);
  const TabId last = model.Add({}, true, true);
  CHECK(model.active_id() == last);
  CHECK(model.active_index() == 2);
}

TEST(CloseActiveSelectsNeighbour) {
  TabModel model(FixedClock);
  Recorder recorder;
  model.AddObserver(&recorder);
  model.Restore({}, 0);
  const TabId a = model.Add(L"a", true);
  const TabId b = model.Add(L"b", true);
  model.Close(b);
  CHECK(recorder.closing == b);
  CHECK(recorder.current == a);
  CHECK(model.active_id() == a);
}

TEST(CloseActiveGoesToTheLastInFront) {
  TabModel model(FixedClock);
  model.SetCloseToLast(true);
  model.Restore({}, 0);
  const TabId first = model.active_id();
  const TabId a = model.Add(L"a", true);
  const TabId b = model.Add(L"b", true);
  model.Add(L"never", false);
  model.Select(first);
  model.Select(b);
  model.Close(b);
  CHECK(model.active_id() == first);
  model.Close(first);
  CHECK(model.active_id() == a);
}

TEST(CloseBeforeActiveKeepsActive) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId first = model.active_id();
  const TabId a = model.Add(L"a", true);
  model.Close(first);
  CHECK(model.active_id() == a);
}

TEST(CloseLastOpensBlank) {
  TabModel model(FixedClock);
  Recorder recorder;
  model.AddObserver(&recorder);
  model.Restore({}, 0);
  model.SetUrl(model.active_id(), L"a");
  model.Close(model.active_id());
  CHECK(model.tabs().size() == 1);
  CHECK(model.tabs()[0].IsBlank());
  CHECK(recorder.current == model.active_id());
  CHECK(model.ReopenClosed());
  CHECK(model.Find(model.active_id())->url == L"a");
  CHECK(!model.ReopenClosed());
}

TEST(MoveKeepsTheActiveTab) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId first = model.active_id();
  const TabId c = model.Add(L"c", false);
  const TabId b = model.Add(L"b", false);
  model.Move(first, 2);
  CHECK(model.tabs()[0].id == b && model.tabs()[1].id == c && model.tabs()[2].id == first);
  CHECK(model.active_id() == first);
  model.Move(c, 0);
  CHECK(model.tabs()[0].id == c && model.tabs()[1].id == b);
  CHECK(model.active_id() == first);
  model.Move(c, 9);
  model.Move(kNoTab, 0);
  CHECK(model.tabs()[0].id == c);
}

TEST(SelectOffsetWraps) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  model.Add(L"a", false);
  model.Add(L"b", false);
  model.SelectOffset(-1);
  CHECK(model.active_index() == 2);
  model.SelectOffset(1);
  CHECK(model.active_index() == 0);
}
