// The pages the user keeps, in an order of their own, some of them in folders. Few, so all of them
// stay in memory.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/history.h"

namespace sill {

class Bookmarks {
 public:
  // One per line, in the format of the history, with the folder after a fourth tab when it has one.
  static Bookmarks Decode(std::string_view data);
  std::string Encode() const;

  // A name a folder can have: on one line, without spaces at its ends, not too long.
  static std::wstring FolderName(std::wstring_view text);

  // The address that the text typed for one means, or nothing when it is not one of the web.
  static std::optional<std::wstring> AddressOf(std::wstring_view text);

  const std::vector<Visit>& items() const { return items_; }  // every one, in folders or not
  const std::wstring& FolderOf(size_t index) const { return folders_[index]; }
  // Indexes into items() of those outside folders, and the folders in the order of their first.
  const std::vector<size_t>& loose() const { return loose_; }
  const std::vector<std::wstring>& folders() const { return folder_names_; }
  std::vector<size_t> In(std::wstring_view folder) const;  // indexes into items()
  bool Contains(std::wstring_view url) const;

  // Puts it last. False when the address is there already or is not one of the web.
  bool Add(Visit page, std::wstring_view folder = {});
  // False when it is not there or has that title already.
  bool Retitle(std::wstring_view url, std::wstring_view title);
  // Its address, title and folder ("" for none). One that changes folder goes last in the new one.
  // False when nothing changes: also when it is not there, or the new address is another's or not
  // one of the web.
  bool Edit(std::wstring_view url, std::wstring_view address, std::wstring_view title,
            std::wstring_view folder);
  // Into a folder, which is new when there is none of that name, or out of its own with "".
  bool File(std::wstring_view url, std::wstring_view folder);
  // To the place of another one. False when nothing changes.
  bool MoveFolder(std::wstring_view from, std::wstring_view to);
  // Into the one of that name when there is one. False when nothing changes.
  bool RenameFolder(std::wstring_view from, std::wstring_view to);
  // Its bookmarks stay, outside folders. False when there is no such folder.
  bool RemoveFolder(std::wstring_view folder);
  void Move(size_t from, size_t to);  // indexes into items(); it keeps its folder
  // Indexes into In(folder). Nothing outside it moves, and the folders keep their order. False when
  // nothing changes.
  bool MoveIn(std::wstring_view folder, size_t from, size_t to);
  bool Remove(std::wstring_view url);  // false when it is not there

 private:
  void Index();
  bool Refile(std::wstring_view from, std::wstring_view to);  // every one of that folder

  std::vector<Visit> items_;
  std::vector<std::wstring> folders_;  // of each one of items_, "" for none
  std::vector<size_t> loose_;
  std::vector<std::wstring> folder_names_;
};

}  // namespace sill
