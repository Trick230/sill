#include "core/download_list.h"

#include <algorithm>
#include <utility>

#include "core/lower_case.h"
#include "core/records.h"

namespace sill {
namespace {

constexpr std::string_view kHeader = "sill-downloads 1";

// Failures that are known are written as states after these.
constexpr int kFailureFirst = 10;

int WrittenState(const Download& d) {
  return d.state == DownloadState::kFailed && d.failure != DownloadFailure::kUnknown
             ? kFailureFirst + static_cast<int>(d.failure)
             : static_cast<int>(d.state);
}

}  // namespace

double Download::Progress() const {
  if (total <= 0) return -1;
  return std::clamp(static_cast<double>(received) / static_cast<double>(total), 0.0, 1.0);
}

uint32_t DownloadList::Add(Download download) {
  download.id = next_id_++;
  const uint32_t id = download.id;
  items_.insert(items_.begin(), std::move(download));
  while (items_.size() > kMax) {
    const auto last = std::ranges::find_if(items_.rbegin(), items_.rend(),
                                           [](const Download& d) { return !d.IsActive(); });
    if (last == items_.rend()) break;
    items_.erase(std::next(last).base());
  }
  return id;
}

Download* DownloadList::Find(uint32_t id) {
  const auto it = std::ranges::find(items_, id, &Download::id);
  return it == items_.end() ? nullptr : &*it;
}

void DownloadList::Remove(uint32_t id) {
  std::erase_if(items_, [id](const Download& d) { return d.id == id && !d.IsActive(); });
}

void DownloadList::RemoveFinished() {
  std::erase_if(items_, [](const Download& d) { return !d.IsActive(); });
}

size_t DownloadList::active_count() const {
  return static_cast<size_t>(std::ranges::count_if(items_, &Download::IsActive));
}

float DownloadList::ActiveProgress() const {
  double sum = 0;
  size_t count = 0;
  for (const Download& d : items_) {
    if (!d.IsActive()) continue;
    sum += std::max(d.Progress(), 0.0);
    ++count;
  }
  return count == 0 ? -1.0f : static_cast<float>(sum / static_cast<double>(count));
}

void DownloadList::RemoveTransient() {
  std::erase_if(items_, [](const Download& item) { return item.transient; });
}

std::string DownloadList::Encode() const {
  std::string out(kHeader);
  out += '\n';
  for (const Download& d : items_) {
    if (d.transient) continue;
    out += std::to_string(d.time) + '\t' + std::to_string(WrittenState(d)) + '\t' +
           std::to_string(d.received) + '\t' + std::to_string(d.total) + '\t' + ToField(d.url) +
           '\t' + ToField(d.path) + '\n';
  }
  return out;
}

void DownloadList::Decode(std::string_view data) {
  items_.clear();
  if (TakeField(data, '\n') != kHeader) return;
  while (!data.empty() && items_.size() < kMax) {
    std::string_view line = TakeField(data, '\n');
    const auto time = ToNumber(TakeField(line, '\t'));
    const auto state = ToNumber(TakeField(line, '\t'));
    const auto received = ToNumber(TakeField(line, '\t'));
    const auto total = ToNumber(TakeField(line, '\t'));
    const bool failure =
        state && *state > kFailureFirst && *state < kFailureFirst + kDownloadFailures;
    if (!time || !state || !received || !total || *state < 0 ||
        (*state > static_cast<int>(DownloadState::kCancelled) && !failure)) {
      continue;
    }
    Download d;
    d.id = next_id_++;
    d.time = *time;
    d.state = failure ? DownloadState::kFailed : static_cast<DownloadState>(*state);
    if (failure) d.failure = static_cast<DownloadFailure>(*state - kFailureFirst);
    if (d.IsActive()) d.state = DownloadState::kFailed;
    d.received = *received;
    d.total = *total;
    d.url = FromUtf8(TakeField(line, '\t'));
    d.path = FromUtf8(line);
    if (!d.path.empty()) items_.push_back(std::move(d));
  }
}

bool MayBeAskedAbout(std::wstring_view path) {
  const std::wstring name = LowerCase(FileName(path));
  const size_t dot = name.rfind(L'.');
  if (dot == std::wstring::npos) return false;
  constexpr std::wstring_view kTypes[] = {
      L"7z",          L"appinstaller", L"appx", L"bat", L"cab",  L"chm",        L"cmd",
      L"com",         L"cpl",          L"dll",  L"exe", L"gz",   L"hta",        L"img",
      L"inf",         L"iso",          L"jar",  L"js",  L"jse",  L"lnk",        L"msc",
      L"msi",         L"msix",         L"msp",  L"pif", L"ps1",  L"rar",        L"reg",
      L"scr",         L"sys",          L"tar",  L"url", L"vbe",  L"vbs",        L"vhd",
      L"vhdx",        L"wsf",          L"xll",  L"xz",  L"zip",  L"appxbundle", L"msu",
      L"application", L"jnlp",         L"tgz",  L"bz2", L"docm", L"xlsm",       L"pptm",
      L"psm1",        L"scf",          L"ws",   L"wsh", L"vb",   L"msixbundle"};
  return std::ranges::find(kTypes, std::wstring_view(name).substr(dot + 1)) != std::end(kTypes);
}

std::wstring FailureText(DownloadFailure failure) {
  switch (failure) {
    case DownloadFailure::kHarmful:
      return L"Refused: it may be harmful";
    case DownloadFailure::kPolicy:
      return L"Refused by the rules of this PC";
    case DownloadFailure::kUnchecked:
      return L"Refused: it could not be checked";
    case DownloadFailure::kSpace:
      return L"Failed: the disk is full";
    case DownloadFailure::kAccess:
      return L"Failed: the folder cannot be written to";
    case DownloadFailure::kName:
      return L"Failed: the name is too long";
    case DownloadFailure::kTooLarge:
      return L"Failed: the file is too large";
    case DownloadFailure::kFile:
      return L"Failed: the file could not be written";
    case DownloadFailure::kNetwork:
      return L"Failed: the connection was lost";
    case DownloadFailure::kServer:
      return L"Failed: the site did not give the file";
    case DownloadFailure::kRights:
      return L"Failed: the site did not allow it";
    case DownloadFailure::kCertificate:
      return L"Failed: the site could not be trusted";
    case DownloadFailure::kUnknown:
      break;
  }
  return L"Failed";
}

std::wstring SizeText(int64_t bytes) {
  if (bytes < 0) return {};
  if (bytes < 1'000) return std::to_wstring(bytes) + L" B";
  constexpr const wchar_t* kUnits[] = {L" KB", L" MB", L" GB", L" TB"};
  int64_t unit = 1'000;
  size_t i = 0;
  // Rounding must not give "1000.0 KB".
  while (i + 1 < std::size(kUnits) && (bytes + unit / 20) / unit >= 1'000) {
    unit *= 1'000;
    ++i;
  }
  const int64_t tenths = (bytes + unit / 20) / (unit / 10);
  return std::to_wstring(tenths / 10) + L'.' + std::to_wstring(tenths % 10) + kUnits[i];
}

std::wstring FileName(std::wstring_view path) {
  const size_t slash = path.find_last_of(L"\\/");
  return std::wstring(slash == std::wstring_view::npos ? path : path.substr(slash + 1));
}

}  // namespace sill
