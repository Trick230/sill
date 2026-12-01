#include "core/spaces.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "core/records.h"
#include "core/utf.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-spaces 1";
constexpr size_t kMaxName = 60;
constexpr size_t kMaxSpaces = 200;
constexpr int64_t kMaxId = 1'000'000'000;

std::wstring Name(std::wstring name, const wchar_t* otherwise) {
  if (name.size() > kMaxName) name.resize(kMaxName);
  return name.find_first_not_of(L" \t") == std::wstring::npos ? otherwise : name;
}

std::optional<uint32_t> TakeId(std::string_view& line) {
  const auto number = ToNumber(TakeField(line, '\t'));
  if (!number || *number < 1 || *number > kMaxId) {
    return std::nullopt;
  }
  return static_cast<uint32_t>(*number);
}

int TakeChoice(std::string_view& line, int count) {
  const auto number = ToNumber(TakeField(line, '\t'));
  return number && *number >= 0 && *number < count ? static_cast<int>(*number) : 0;
}

}  // namespace

Spaces::Spaces()
    : profiles_{{.id = kFirstProfile, .name = L"Personal"}},
      spaces_{{.id = kFirstSpace, .profile = kFirstProfile, .name = L"Personal"}},
      last_{kFirstSpace} {}

Spaces Spaces::Decode(std::string_view data) {
  std::string_view header = TakeField(data, '\n');
  if (header.ends_with('\r')) header.remove_suffix(1);
  if (header != kHeader) return {};
  Spaces out;
  out.profiles_.clear();
  out.spaces_.clear();
  out.last_.clear();
  SpaceId active = 0;
  uint32_t highest = 1;
  while (!data.empty()) {
    std::string_view line = TakeField(data, '\n');
    if (line.ends_with('\r')) line.remove_suffix(1);
    const std::string_view kind = TakeField(line, '\t');
    const auto id = TakeId(line);
    if (!id) continue;
    if (kind == "next") {
      highest = std::max(highest, *id - 1);
      continue;
    }
    highest = std::max(highest, *id);
    if (kind == "profile" && !out.FindProfile(*id)) {
      out.profiles_.push_back({.id = *id, .name = Name(FromUtf8(line), L"Profile")});
    } else if (kind == "space" && !out.FindSpace(*id)) {
      Space space;
      space.id = *id;
      space.profile = TakeId(line).value_or(0);
      space.colour = TakeChoice(line, kColours);
      space.icon = TakeChoice(line, kIcons);
      space.apart = TakeField(line, '\t') == "1";
      space.name = Name(FromUtf8(line), L"Space");
      if (out.FindProfile(space.profile) && out.spaces_.size() < kMaxSpaces)
        out.spaces_.push_back(std::move(space));
    } else if (kind == "last" && out.FindSpace(*id)) {
      std::erase(out.last_, *id);
      out.last_.push_back(*id);
      active = *id;
    }
  }
  // A profile always has a space, and the first is always there.
  std::erase_if(out.profiles_, [&](const Profile& profile) {
    return profile.id != kFirstProfile && out.SpacesOf(profile.id).empty();
  });
  if (!out.FindProfile(kFirstProfile)) {
    out.profiles_.insert(out.profiles_.begin(), {.id = kFirstProfile, .name = L"Personal"});
  }
  out.next_id_ = highest + 1;
  if (out.SpacesOf(kFirstProfile).empty()) {
    // Its own number may be that of a space of another profile.
    const SpaceId id = out.FindSpace(kFirstSpace) ? out.next_id_++ : kFirstSpace;
    out.spaces_.push_back({.id = id, .profile = kFirstProfile, .name = L"Personal"});
  }
  if (!out.SetActive(active)) out.SetActive(out.LastOf(kFirstProfile));
  return out;
}

std::string Spaces::Encode() const {
  std::string out(kHeader);
  out += "\nnext\t" + std::to_string(next_id_) + '\n';
  for (const Profile& profile : profiles_) {
    out += "profile\t" + std::to_string(profile.id) + '\t' + ToField(profile.name) + '\n';
  }
  for (const Space& space : spaces_) {
    out += "space\t" + std::to_string(space.id) + '\t' + std::to_string(space.profile) + '\t' +
           std::to_string(space.colour) + '\t' + std::to_string(space.icon) + '\t' +
           (space.apart ? '1' : '0') + '\t' + ToField(space.name) + '\n';
  }
  for (const SpaceId id : last_) out += "last\t" + std::to_string(id) + '\n';
  return out;
}

std::vector<Space> Spaces::SpacesOf(ProfileId profile) const {
  std::vector<Space> out;
  std::ranges::copy_if(spaces_, std::back_inserter(out),
                       [profile](const Space& space) { return space.profile == profile; });
  return out;
}

const Profile* Spaces::FindProfile(ProfileId id) const {
  const auto it = std::ranges::find(profiles_, id, &Profile::id);
  return it == profiles_.end() ? nullptr : &*it;
}

const Space* Spaces::FindSpace(SpaceId id) const {
  const auto it = std::ranges::find(spaces_, id, &Space::id);
  return it == spaces_.end() ? nullptr : &*it;
}

Space* Spaces::Mutable(SpaceId id) {
  const auto it = std::ranges::find(spaces_, id, &Space::id);
  return it == spaces_.end() ? nullptr : &*it;
}

bool Spaces::SetActive(SpaceId id) {
  if (!FindSpace(id)) return false;
  active_ = id;
  std::erase(last_, id);
  last_.push_back(id);
  return true;
}

SpaceId Spaces::LastOf(ProfileId profile) const {
  for (auto it = last_.rbegin(); it != last_.rend(); ++it) {
    const Space* space = FindSpace(*it);
    if (space && space->profile == profile) return *it;
  }
  const auto it = std::ranges::find(spaces_, profile, &Space::profile);
  return it == spaces_.end() ? 0 : it->id;
}

SpaceId Spaces::AddProfile(std::wstring name) {
  if (spaces_.size() >= kMaxSpaces) return 0;
  name = Name(std::move(name), L"Profile");
  const ProfileId id = next_id_++;
  profiles_.push_back({.id = id, .name = name});
  return AddSpace(id, std::move(name), false);
}

SpaceId Spaces::AddSpace(ProfileId profile, std::wstring name, bool apart) {
  if (!FindProfile(profile) || spaces_.size() >= kMaxSpaces) return 0;
  const SpaceId id = next_id_++;
  spaces_.push_back(
      {.id = id, .profile = profile, .name = Name(std::move(name), L"Space"), .apart = apart});
  return id;
}

void Spaces::RenameProfile(ProfileId id, std::wstring name) {
  const auto it = std::ranges::find(profiles_, id, &Profile::id);
  if (it != profiles_.end()) it->name = Name(std::move(name), L"Profile");
}

void Spaces::RenameSpace(SpaceId id, std::wstring name) {
  if (Space* space = Mutable(id)) space->name = Name(std::move(name), L"Space");
}

void Spaces::SetLook(SpaceId id, int colour, int icon) {
  Space* space = Mutable(id);
  if (!space) return;
  space->colour = std::clamp(colour, 0, kColours - 1);
  space->icon = std::clamp(icon, 0, kIcons - 1);
}

void Spaces::MoveSpace(SpaceId id, size_t index) {
  const Space* found = FindSpace(id);
  if (!found) return;
  std::vector<Space> own = SpacesOf(found->profile);
  if (index >= own.size()) return;
  const auto from = std::ranges::find(own, id, &Space::id);
  Space moved = *from;
  own.erase(from);
  own.insert(own.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  // In the places that those of the profile have among all.
  const ProfileId profile = own.front().profile;
  auto next = own.begin();
  for (Space& space : spaces_) {
    if (space.profile == profile) space = *next++;
  }
}

bool Spaces::RemoveProfile(ProfileId id) {
  if (id == kFirstProfile || !FindProfile(id) || active().profile == id) return false;
  for (const Space& space : SpacesOf(id)) std::erase(last_, space.id);
  std::erase_if(spaces_, [id](const Space& space) { return space.profile == id; });
  std::erase_if(profiles_, [id](const Profile& profile) { return profile.id == id; });
  return true;
}

bool Spaces::RemoveSpace(SpaceId id) {
  const Space* space = FindSpace(id);
  if (!space || id == active_ || SpacesOf(space->profile).size() < 2) return false;
  std::erase(last_, id);
  std::erase_if(spaces_, [id](const Space& other) { return other.id == id; });
  return true;
}

std::wstring Spaces::StoreOf(const Space& space) const {
  return space.apart ? L"space-" + std::to_wstring(space.id) : StoreOf(space.profile);
}

std::wstring Spaces::StoreOf(ProfileId profile) const {
  return profile == kFirstProfile ? std::wstring() : L"profile-" + std::to_wstring(profile);
}

}  // namespace sill
