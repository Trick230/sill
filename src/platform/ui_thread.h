// Runs work on the UI thread after the current message, and reports low system memory.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>

#include "platform/handle.h"

namespace sill {

class UiThread {
 public:
  UiThread() = default;
  ~UiThread();
  UiThread(const UiThread&) = delete;
  UiThread& operator=(const UiThread&) = delete;

  bool Create();

  // Safe to call from inside an engine callback. Tasks still queued at destruction are dropped.
  void Post(std::function<void()> task);

  void PostDelayed(uint32_t milliseconds, std::function<void()> task);

  // Posts from any thread, and outlives this object.
  std::function<void(std::function<void()>)> Poster() const;

  // `callback` runs when Windows reports low memory. Call ArmLowMemory again to be told once more.
  void SetLowMemoryCallback(std::function<void()> callback);
  void ArmLowMemory();

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  static void CALLBACK OnLowMemoryWait(PVOID context, BOOLEAN timed_out);
  void DisarmLowMemory();

  HWND hwnd_ = nullptr;
  UniqueHandle low_memory_;
  HANDLE wait_ = nullptr;
  std::function<void()> low_memory_callback_;
  std::map<UINT_PTR, std::function<void()>> delayed_;
  UINT_PTR next_timer_ = 1;
};

}  // namespace sill
