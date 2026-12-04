#include "core/tab_model.h"

#include "core/session_codec.h"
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
  CHECK(!model.TakeEmptied());
  model.Close(model.active_id());
  CHECK(model.tabs().size() == 1);
  CHECK(model.tabs()[0].IsBlank());
  CHECK(model.TakeEmptied());
  CHECK(!model.TakeEmptied());  // once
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

TEST(ASpaceGoesToAnotherModel) {
  TabId ids = 1;
  TabModel from([] { return uint64_t{0}; }, &ids);
  TabModel to([] { return uint64_t{0}; }, &ids);
  from.Restore({}, 0, 1);
  const TabId kept = from.Add(L"https://kept", true);
  const TabId closed = from.Add(L"https://closed", true);
  from.Close(closed);
  from.SwitchSpace(2);
  CHECK(!to.TabsOf(1) && from.TabsOf(1));
  to.PutSpace(1, from.TakeSpace(1));
  to.Enter(1);
  CHECK(!from.TabsOf(1) && !from.Find(kept));
  CHECK(to.space() == 1 && to.active_id() == kept && to.tabs().size() == 2);
  to.ReopenClosed();
  CHECK(to.tabs().size() == 3 && to.active_id() != closed);
  CHECK(!from.Find(to.active_id()));
  CHECK(from.TakeSpace(7).tabs.empty());
}

TEST(PinnedTabsStayFirst) {
  TabModel model([] { return uint64_t{0}; });
  std::vector<Tab> tabs(4);
  for (size_t i = 0; i < tabs.size(); ++i) tabs[i].url = L"https://" + std::to_wstring(i);
  model.Restore(std::move(tabs), 1);
  const TabId first = model.tabs()[0].id;
  const TabId last = model.tabs()[3].id;
  const TabId active = model.active_id();
  model.Pin(last, true);
  CHECK(model.tabs()[0].id == last && model.active_id() == active);
  model.Pin(first, true);
  CHECK(model.tabs()[1].id == first);
  model.Move(active, 0);
  CHECK(model.tabs()[2].id == active);
  model.Move(last, 3);
  CHECK(model.tabs()[1].id == last);
  model.Pin(last, false);
  CHECK(model.tabs()[1].id == last && !model.tabs()[1].pinned);
  model.Select(first);
  const TabId added = model.Add(L"https://new", false);
  CHECK(model.tabs()[1].id == added);
}

TEST(TabsOfAGroupAreTogether) {
  TabModel model([] { return uint64_t{0}; });
  std::vector<Tab> tabs(4);
  for (size_t i = 0; i < tabs.size(); ++i) tabs[i].url = L"https://" + std::to_wstring(i);
  model.Restore(std::move(tabs), 0);
  const TabId first = model.tabs()[0].id;
  const TabId last = model.tabs()[3].id;
  model.SetGroup(first, 2);
  model.SetGroup(last, 2);
  CHECK(model.tabs()[1].id == last);
  const TabId added = model.Add(L"https://new", false);
  CHECK(model.Find(added)->group == 0);
  model.Join(added, first);
  CHECK(model.Find(added)->group == 2);
  model.SetGroup(added, 99);
  CHECK(model.Find(added)->group == 2);
}

TEST(SessionKeepsWhatTabsAre) {
  std::vector<Tab> tabs(2);
  tabs[0].url = L"https://a";
  tabs[0].pinned = true;
  tabs[0].muted = true;
  tabs[0].group = 5;
  tabs[1].url = L"https://b";
  const auto session = DecodeSession(EncodeSession(tabs, 1));
  CHECK(session.has_value());
  CHECK(session->active == 1);
  CHECK(session->tabs[0].pinned && session->tabs[0].muted && session->tabs[0].group == 5);
  CHECK(!session->tabs[1].pinned && session->tabs[1].group == 0);
}
