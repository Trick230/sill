#include "core/bookmarks.h"

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <utility>

#include "core/lower_case.h"
#include "core/records.h"
#include "core/url_input.h"

namespace sill {
namespace {

constexpr size_t kMaxFolderName = 60;

}  // namespace

Bookmarks Bookmarks::Decode(std::string_view data) {
  Bookmarks out;
  if (data.starts_with("\xEF\xBB\xBF")) data.remove_prefix(3);
  while (!data.empty()) {
    std::string line(TakeField(data, '\n'));  // edited by hand: the last one counts without its end
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::wstring folder;
    if (std::ranges::count(line, '\t') >= 3) {
      const size_t tab = line.rfind('\t');
      folder = FolderName(FromUtf8(std::string_view(line).substr(tab + 1)));
      line.resize(tab);
    }
    for (Visit& page : DecodeHistory(line + '\n')) {
      if (out.Contains(page.url)) continue;
      out.items_.push_back(std::move(page));
      out.folders_.push_back(folder);
    }
  }
  out.Index();
  return out;
}

std::string Bookmarks::Encode() const {
  std::string out;
  for (size_t i = 0; i < items_.size(); ++i) {
    out += EncodeVisit(items_[i]);
    if (folders_[i].empty()) continue;
    out.back() = '\t';
    out += ToField(folders_[i]) + '\n';
  }
  return out;
}

std::wstring Bookmarks::FolderName(std::wstring_view text) {
  std::wstring out;
  for (const wchar_t c : text.substr(0, kMaxFolderName)) out += c < 0x20 ? L' ' : c;
  if (!out.empty() && out.back() >= 0xD800 && out.back() < 0xDC00) out.pop_back();  // half a pair
  const auto space = [](wchar_t c) { return std::iswspace(static_cast<std::wint_t>(c)) != 0; };
  while (!out.empty() && space(out.back())) out.pop_back();
  const auto first = std::ranges::find_if_not(out, space);
  out.erase(out.begin(), first);
  return out;
}

std::optional<std::wstring> Bookmarks::AddressOf(std::wstring_view text) {
  // With no search, what is not an address comes back without a scheme.
  std::optional<std::wstring> url = ResolveInput(text, {});
  if (!url || !IsWorthKeeping(*url) || Host(*url).empty()) return std::nullopt;
  // As the engine writes it, so that the star knows the page. Not done: a port that is the usual
  // one, and names outside ASCII.
  const size_t start = url->find(L"://") + 3;
  const size_t end = std::min(url->find_first_of(L"/?#", start), url->size());
  if (end == url->size() || (*url)[end] != L'/') url->insert(end, 1, L'/');
  const size_t user = std::wstring_view(*url).substr(0, end).rfind(L'@');
  const size_t host = user == std::wstring_view::npos ? start : user + 1;
  for (size_t i = 0; i < end; ++i) {
    if (i < start || i >= host) (*url)[i] = LowerCase((*url)[i]);
  }
  return url;
}

void Bookmarks::Index() {
  loose_.clear();
  folder_names_.clear();
  for (size_t i = 0; i < items_.size(); ++i) {
    if (folders_[i].empty()) {
      loose_.push_back(i);
    } else if (std::ranges::find(folder_names_, folders_[i]) == folder_names_.end()) {
      folder_names_.push_back(folders_[i]);
    }
  }
}

std::vector<size_t> Bookmarks::In(std::wstring_view folder) const {
  std::vector<size_t> out;
  for (size_t i = 0; i < items_.size(); ++i) {
    if (folders_[i] == folder) out.push_back(i);
  }
  return out;
}

bool Bookmarks::Contains(std::wstring_view url) const {
  return std::ranges::find(items_, url, &Visit::url) != items_.end();
}

bool Bookmarks::Add(Visit page, std::wstring_view folder) {
  if (!IsWorthKeeping(page.url) || Contains(page.url)) return false;
  items_.push_back(std::move(page));
  folders_.push_back(FolderName(folder));
  Index();
  return true;
}

bool Bookmarks::Retitle(std::wstring_view url, std::wstring_view title) {
  const auto it = std::ranges::find(items_, url, &Visit::url);
  if (it == items_.end() || it->title == title) return false;
  it->title = title;
  return true;
}

bool Bookmarks::Edit(std::wstring_view url, std::wstring_view address, std::wstring_view title,
                     std::wstring_view folder) {
  const auto it = std::ranges::find(items_, url, &Visit::url);
  if (it == items_.end()) return false;
  const bool moved = address != url;
  if (moved && (!IsWorthKeeping(address) || Contains(address))) return false;
  const size_t index = static_cast<size_t>(it - items_.begin());
  const std::wstring name = FolderName(folder);
  const bool changed = moved || it->title != title;
  it->title = title;
  if (moved) it->url = address;  // last: url may be a view of it
  if (name == folders_[index]) return changed;
  folders_[index] = name;
  // After the last one of a folder and not after all, so that a folder stays together.
  size_t to = items_.size() - 1;
  if (const std::vector<size_t> in = In(name); !name.empty() && in.size() > 1) {
    const size_t last = in.back() == index ? in[in.size() - 2] : in.back();
    to = last > index ? last : last + 1;
  }
  Move(index, to);
  return true;
}

bool Bookmarks::File(std::wstring_view url, std::wstring_view folder) {
  const auto it = std::ranges::find(items_, url, &Visit::url);
  return it != items_.end() && Edit(url, url, std::wstring(it->title), folder);
}

bool Bookmarks::MoveFolder(std::wstring_view from, std::wstring_view to) {
  const auto a = std::ranges::find(folder_names_, from);
  const auto b = std::ranges::find(folder_names_, to);
  if (a == folder_names_.end() || b == folder_names_.end() || a == b) return false;
  if (a < b) std::rotate(a, a + 1, b + 1);
  if (b < a) std::rotate(b, a, a + 1);
  // The places that folders have are filled again, one folder after another. Those outside stay.
  std::vector<size_t> order;
  for (const std::wstring& name : folder_names_)
    std::ranges::copy(In(name), std::back_inserter(order));
  std::vector<Visit> items = items_;
  std::vector<std::wstring> folders = folders_;
  size_t next = 0;
  for (size_t i = 0; i < items.size(); ++i) {
    if (folders_[i].empty()) continue;
    items[i] = items_[order[next]];
    folders[i] = folders_[order[next]];
    ++next;
  }
  items_ = std::move(items);
  folders_ = std::move(folders);
  Index();
  return true;
}

bool Bookmarks::RenameFolder(std::wstring_view from, std::wstring_view to) {
  const std::wstring name = FolderName(to);
  return !name.empty() && name != from && Refile(from, name);
}

bool Bookmarks::RemoveFolder(std::wstring_view folder) { return Refile(folder, {}); }

bool Bookmarks::Refile(std::wstring_view from, std::wstring_view to) {
  if (from.empty()) return false;
  bool changed = false;
  for (std::wstring& folder : folders_) {
    if (folder != from) continue;
    folder = to;
    changed = true;
  }
  Index();
  return changed;
}

void Bookmarks::Move(size_t from, size_t to) {
  if (from >= items_.size() || to >= items_.size()) return;
  const auto at = [](auto& list, size_t i) {
    return list.begin() + static_cast<std::ptrdiff_t>(i);
  };
  Visit page = std::move(items_[from]);
  std::wstring folder = std::move(folders_[from]);
  items_.erase(at(items_, from));
  folders_.erase(at(folders_, from));
  items_.insert(at(items_, to), std::move(page));
  folders_.insert(at(folders_, to), std::move(folder));
  Index();
}

bool Bookmarks::MoveIn(std::wstring_view folder, size_t from, size_t to) {
  const std::vector<size_t> in = In(folder);
  if (from >= in.size() || to >= in.size() || from == to) return false;
  for (; from < to; ++from) std::swap(items_[in[from]], items_[in[from + 1]]);
  for (; from > to; --from) std::swap(items_[in[from]], items_[in[from - 1]]);
  return true;
}

bool Bookmarks::Remove(std::wstring_view url) {
  const auto it = std::ranges::find(items_, url, &Visit::url);
  if (it == items_.end()) return false;
  const auto index = it - items_.begin();
  items_.erase(it);
  folders_.erase(folders_.begin() + index);
  Index();
  return true;
}

}  // namespace sill
