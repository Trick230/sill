#include "core/spaces.h"

#include "core/tab_model.h"
#include "test.h"

using namespace sill;

namespace {

uint64_t FixedClock() { return 1'000; }

}  // namespace

TEST(SpacesStartWithOne) {
  const Spaces spaces;
  CHECK(spaces.profiles().size() == 1);
  CHECK(spaces.active().id == kFirstSpace);
  CHECK(spaces.StoreOf(spaces.active()).empty());
}

TEST(SpacesKeepTheirStores) {
  Spaces spaces;
  const SpaceId with = spaces.AddSpace(kFirstProfile, L"With", false);
  const SpaceId apart = spaces.AddSpace(kFirstProfile, L"Apart", true);
  const SpaceId work = spaces.AddProfile(L"Work");
  const SpaceId more = spaces.AddSpace(spaces.FindSpace(work)->profile, L"More", false);
  CHECK(spaces.StoreOf(*spaces.FindSpace(with)).empty());
  CHECK(!spaces.StoreOf(*spaces.FindSpace(apart)).empty());
  CHECK(spaces.StoreOf(*spaces.FindSpace(work)) != spaces.StoreOf(*spaces.FindSpace(apart)));
  CHECK(spaces.StoreOf(*spaces.FindSpace(work)) == spaces.StoreOf(*spaces.FindSpace(more)));
}

TEST(SpacesComeBackAsTheyWere) {
  Spaces spaces;
  const SpaceId a = spaces.AddSpace(kFirstProfile, L"Café\tand", true);
  spaces.SetLook(a, 3, 5);
  const SpaceId work = spaces.AddProfile(L"Work");
  spaces.SetActive(a);
  spaces.SetActive(work);
  const Spaces back = Spaces::Decode(spaces.Encode());
  CHECK(back.profiles().size() == 2);
  CHECK(back.spaces().size() == 3);
  CHECK(back.active().id == work);
  CHECK(back.LastOf(kFirstProfile) == a);
  CHECK(back.FindSpace(a)->name == L"Café and");
  CHECK(back.FindSpace(a)->colour == 3);
  CHECK(back.FindSpace(a)->icon == 5);
  CHECK(back.FindSpace(a)->apart);
  CHECK(back.Encode() == spaces.Encode());
}

TEST(SpacesNeverUseANumberAgain) {
  Spaces spaces;
  const SpaceId gone = spaces.AddSpace(kFirstProfile, L"Gone", true);
  CHECK(spaces.RemoveSpace(gone));
  Spaces back = Spaces::Decode(spaces.Encode());
  CHECK(back.AddSpace(kFirstProfile, L"New", true) != gone);
}

TEST(SpacesKeepWhatHasToStay) {
  Spaces spaces;
  CHECK(!spaces.RemoveSpace(kFirstSpace));
  CHECK(!spaces.RemoveProfile(kFirstProfile));
  const SpaceId work = spaces.AddProfile(L"Work");
  const ProfileId profile = spaces.FindSpace(work)->profile;
  CHECK(!spaces.RemoveSpace(work));
  spaces.SetActive(work);
  CHECK(!spaces.RemoveProfile(profile));
  spaces.SetActive(kFirstSpace);
  CHECK(spaces.RemoveProfile(profile));
  CHECK(!spaces.FindSpace(work));
}

TEST(SpacesAreLimited) {
  Spaces spaces;
  while (spaces.AddSpace(kFirstProfile, L"more", false) != 0) {
  }
  CHECK(spaces.AddProfile(L"Work") == 0);
  CHECK(spaces.profiles().size() == 1);
  const SpaceId last = spaces.spaces().back().id;
  spaces.SetActive(last);
  CHECK(Spaces::Decode(spaces.Encode()).active().id == last);
}

TEST(SpacesMoveInsideTheirProfile) {
  Spaces spaces;
  const SpaceId a = spaces.AddSpace(kFirstProfile, L"a", false);
  const SpaceId work = spaces.AddProfile(L"Work");
  const SpaceId b = spaces.AddSpace(kFirstProfile, L"b", false);
  spaces.MoveSpace(b, 0);
  const auto own = spaces.SpacesOf(kFirstProfile);
  CHECK(own[0].id == b);
  CHECK(own[1].id == kFirstSpace);
  CHECK(own[2].id == a);
  CHECK(spaces.FindSpace(work) != nullptr);
}

TEST(SpacesDamagedAreMadeWhole) {
  CHECK(Spaces::Decode("").spaces().size() == 1);
  CHECK(Spaces::Decode("something else\nspace\t9\t1\t0\t0\t0\tx\n").spaces().size() == 1);
  // A space of no profile, a profile of no space, and nothing of the first.
  const Spaces spaces = Spaces::Decode(
      "sill-spaces "
      "1\nprofile\t4\tWork\nprofile\t5\tEmpty\nspace\t1\t4\t99\t-"
      "1\t0\t\nspace\t7\t8\t0\t0\t0\tlost\n");
  CHECK(spaces.profiles().size() == 2);
  CHECK(spaces.FindProfile(kFirstProfile));
  CHECK(!spaces.FindProfile(5));
  CHECK(spaces.spaces().size() == 2);
  CHECK(spaces.FindSpace(1)->name == L"Space");
  CHECK(spaces.FindSpace(1)->colour == 0);
  CHECK(spaces.active().profile == kFirstProfile);
}

TEST(TabsOfEachSpaceStandApart) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId a = model.Add(L"a", true);
  model.SwitchSpace(7);
  CHECK(model.space() == 7);
  CHECK(model.tabs().size() == 1);
  CHECK(model.tabs()[0].IsBlank());
  CHECK(!model.IsHere(a));
  CHECK(model.Find(a) != nullptr);
  CHECK(model.SpaceOf(a) == kFirstSpace);
  model.SetTitle(a, L"while away");
  model.SwitchSpace(kFirstSpace);
  CHECK(model.active_id() == a);
  CHECK(model.Find(a)->title == L"while away");
}

TEST(TabOfAnotherSpaceCanClose) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  const TabId first = model.active_id();
  const TabId a = model.Add(L"a", true);
  model.SwitchSpace(7);
  const TabId here = model.active_id();
  model.Close(a);
  CHECK(!model.Find(a));
  CHECK(model.active_id() == here);
  model.SwitchSpace(kFirstSpace);
  CHECK(model.tabs().size() == 1);
  CHECK(model.active_id() == first);
  // The last one of a space that is not in front leaves a blank one.
  model.SwitchSpace(7);
  model.Close(first);
  model.SwitchSpace(kFirstSpace);
  CHECK(model.tabs().size() == 1);
  CHECK(model.tabs()[0].IsBlank());
}

TEST(ClosedTabsComeBackInTheirSpace) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  model.Close(model.Add(L"a", true));
  model.SwitchSpace(7);
  CHECK(!model.ReopenClosed());
  model.SwitchSpace(kFirstSpace);
  CHECK(model.ReopenClosed());
}

TEST(SpaceThatIsRemovedTakesItsTabs) {
  TabModel model(FixedClock);
  model.Restore({}, 0);
  model.SwitchSpace(7);
  const TabId a = model.Add(L"a", true);
  model.RemoveSpace(7);  // in front: it stays
  CHECK(model.Find(a) != nullptr);
  model.SwitchSpace(kFirstSpace);
  model.RemoveSpace(7);
  CHECK(!model.Find(a));
}
