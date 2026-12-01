// Profiles are whole separate browsers in one: sign-ins, history and bookmarks of their own. Spaces
// are sets of tabs inside a profile, signed in with it or apart from it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

using ProfileId = uint32_t;
using SpaceId = uint32_t;
inline constexpr ProfileId kFirstProfile = 1;
inline constexpr SpaceId kFirstSpace = 1;

struct Profile {
  ProfileId id = kFirstProfile;
  std::wstring name;
};

struct Space {
  SpaceId id = kFirstSpace;
  ProfileId profile = kFirstProfile;
  std::wstring name;
  int colour = 0;  // 0 for none
  int icon = 0;
  bool apart = false;  // signed out of the rest of its profile
};

// There is always a profile with a space, the ones there were before there were others.
class Spaces {
 public:
  static constexpr int kColours = 6;
  static constexpr int kIcons = 12;

  Spaces();
  static Spaces Decode(std::string_view data);
  std::string Encode() const;

  const std::vector<Profile>& profiles() const { return profiles_; }
  const std::vector<Space>& spaces() const { return spaces_; }
  std::vector<Space> SpacesOf(ProfileId profile) const;
  const Profile* FindProfile(ProfileId id) const;
  const Space* FindSpace(SpaceId id) const;

  const Space& active() const { return *FindSpace(active_); }
  bool SetActive(SpaceId id);  // false when there is none
  // Where a profile was left.
  SpaceId LastOf(ProfileId profile) const;

  // Numbers below are not given again.
  void SkipTo(uint32_t next) {
    next_id_ = next > next_id_ && next < 1'000'000'000 ? next : next_id_;
  }
  uint32_t next_id() const { return next_id_; }

  // With its first space, which is returned.
  SpaceId AddProfile(std::wstring name);
  SpaceId AddSpace(ProfileId profile, std::wstring name, bool apart);
  void RenameProfile(ProfileId id, std::wstring name);
  void RenameSpace(SpaceId id, std::wstring name);
  void SetLook(SpaceId id, int colour, int icon);
  void MoveSpace(SpaceId id, size_t index);  // among those of its profile
  // False for what has to stay: the first profile, the last space of a profile, the active space.
  bool RemoveProfile(ProfileId id);
  bool RemoveSpace(SpaceId id);

  // The name of what holds the sign-ins, the sites' data and the history; empty for the first.
  std::wstring StoreOf(const Space& space) const;
  // That of what holds the bookmarks, which the spaces of a profile share.
  std::wstring StoreOf(ProfileId profile) const;

 private:
  Space* Mutable(SpaceId id);

  std::vector<Profile> profiles_;
  std::vector<Space> spaces_;
  std::vector<SpaceId> last_;  // the spaces that were active, each once, the last at the end
  SpaceId active_ = kFirstSpace;
  // Never used again, as stores are named after them and may not be gone yet.
  uint32_t next_id_ = 2;
};

}  // namespace sill
