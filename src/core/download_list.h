// The downloads that are shown, newest first.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sill {

enum class DownloadState { kRunning, kPaused, kDone, kFailed, kCancelled };

struct Download {
  uint32_t id = 0;
  int64_t time = 0;  // when it started, seconds since 1970, UTC
  std::wstring url;
  std::wstring path;
  int64_t received = 0;
  int64_t total = -1;  // negative when the server does not say
  DownloadState state = DownloadState::kRunning;
  bool transient = false;  // of a private tab: never written down

  bool IsActive() const {
    return state == DownloadState::kRunning || state == DownloadState::kPaused;
  }
  // From 0 to 1, or negative when it is not known.
  double Progress() const;
};

class DownloadList {
 public:
  static constexpr size_t kMax = 200;  // the oldest finished ones are forgotten

  uint32_t Add(Download download);  // gives it an id
  Download* Find(uint32_t id);
  void Remove(uint32_t id);  // only from the list: the file stays
  void RemoveFinished();
  void RemoveTransient();

  const std::vector<Download>& items() const { return items_; }
  size_t active_count() const;
  // Of all those under way, from 0 to 1. Negative when there are none.
  float ActiveProgress() const;

  std::string Encode() const;
  // Those that were under way did not survive the program.
  void Decode(std::string_view data);

 private:
  std::vector<Download> items_;
  uint32_t next_id_ = 1;
};

// "12.3 MB", in decimal units as Windows Explorer does not use but web sites do.
std::wstring SizeText(int64_t bytes);

// The last part of a path.
std::wstring FileName(std::wstring_view path);

}  // namespace sill
