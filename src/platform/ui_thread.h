// Runs work on the UI thread after the current message, and reports low system memory.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

#ifdef _WIN32
struct HWND__;
#endif

namespace sill {

struct UiThreadWin;

class UiThread {
 public:
  UiThread();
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

#ifndef _WIN32
  // Runs the loop on this thread until Quit(), which may be called from any thread.
  void Run();
  void Quit();

  // Calls `callback` with the poll events of `fd` (POLLIN, POLLOUT, ...). The source is dropped on
  // POLLERR, POLLHUP and POLLNVAL, after one last call that must drain the fd. Returns an id for
  // Unwatch, or 0 for a bad fd.
  uint64_t Watch(int fd, short events, std::function<void(short)> callback);
  void Unwatch(uint64_t id);
#endif

 private:
  friend struct UiThreadWin;

#ifdef _WIN32
  void DisarmLowMemory();

  HWND__* hwnd_ = nullptr;
  void* low_memory_ = nullptr;
  void* wait_ = nullptr;
  std::map<uintptr_t, std::function<void()>> delayed_;
  uintptr_t next_timer_ = 1;
#else
  struct Impl;
  std::unique_ptr<Impl> impl_;
#endif
  std::function<void()> low_memory_callback_;
};

}  // namespace sill
