// One process per data directory. A second one hands its URL to the first and exits.
#pragma once

#include <windows.h>

#include <string>

#include "platform/handle.h"

namespace sill {

class SingleInstance {
 public:
  explicit SingleInstance(const std::wstring& data_dir);

  // False when another process already owns this data directory.
  bool Acquire();
  void Mark(HWND hwnd) const;
  void Unmark(HWND hwnd) const;  // it no longer shows
  void ForwardToOwner(const std::wstring& url) const;

 private:
  static BOOL CALLBACK FindOwner(HWND hwnd, LPARAM lparam);

  std::wstring key_;  // mutex name and window property
  UniqueHandle mutex_;
};

}  // namespace sill
