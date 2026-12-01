#include "ui/frame_clock.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sill {
namespace {

constexpr wchar_t kClass[] = L"SillFrames";
constexpr UINT kTick = WM_APP + 1;
constexpr DWORD kStack = 64 << 10;
constexpr DWORD kNoCompositorMs = 8;
constexpr float kMostSeconds = 0.05f;
constexpr float kQuickSeconds = 0.0005f;
constexpr int kMostQuick = 3;
constexpr float kTimerSeconds = 0.0156f;

using Wanted = std::pair<HWND, UINT_PTR>;

// Of the UI thread, but for the event.
struct Clock {
  std::vector<Wanted> wanted;
  HWND hwnd = nullptr;  // gets the beats; only for messages
  HANDLE go = nullptr;  // set for one more frame
  bool made = false;    // tried to
  bool works = false;   // otherwise timers of Windows do
  bool asked = false;   // for a frame that did not come yet
  LONGLONG last = 0;
  float seconds = 0;
  uint64_t frames = 0;
};

Clock& TheClock() {
  static Clock clock;
  return clock;
}

LONGLONG Ticks() {
  LARGE_INTEGER ticks;
  QueryPerformanceCounter(&ticks);
  return ticks.QuadPart;
}

float SecondsBetween(LONGLONG from, LONGLONG to) {
  LARGE_INTEGER frequency;
  QueryPerformanceFrequency(&frequency);
  return static_cast<float>(to - from) / static_cast<float>(frequency.QuadPart);
}

struct Worker {
  HWND hwnd;
  HANDLE go;
};

// Waits for the screen, which the UI thread must not. It knows nothing else. One frame at a time:
// the next is only asked for when this one was drawn, so that input is never kept waiting.
DWORD WINAPI Run(void* data) {
  const Worker worker = *static_cast<Worker*>(data);
  int quick = 0;
  while (WaitForSingleObject(worker.go, INFINITE) == WAIT_OBJECT_0) {
    const LONGLONG before = Ticks();
    const bool flushed = SUCCEEDED(DwmFlush());
    // Once it was only late. Again and again there is nothing to wait for, such as no screen.
    quick = SecondsBetween(before, Ticks()) < kQuickSeconds ? quick + 1 : 0;
    if (!flushed || quick > kMostQuick) Sleep(kNoCompositorMs);
    while (!PostMessageW(worker.hwnd, kTick, 0, 0)) {
      if (GetLastError() == ERROR_INVALID_WINDOW_HANDLE) return 0;
      Sleep(kNoCompositorMs);
    }
  }
  return 0;
}

// One at a time.
void Ask(Clock& clock) {
  if (clock.asked) return;
  clock.asked = true;
  SetEvent(clock.go);
}

void OnTick() {
  Clock& clock = TheClock();
  clock.asked = false;
  const LONGLONG now = Ticks();
  clock.seconds = std::clamp(SecondsBetween(clock.last, now), 0.0f, kMostSeconds);
  clock.last = now;
  ++clock.frames;
  const std::vector<Wanted> wanted = clock.wanted;  // what is done may change it
  for (const Wanted& one : wanted) {
    if (!IsWindow(one.first)) {
      FrameClock::Stop(one.first, one.second);
    } else if (std::ranges::find(clock.wanted, one) != clock.wanted.end()) {
      SendMessageW(one.first, WM_TIMER, one.second, 0);
      if (IsWindow(one.first)) UpdateWindow(one.first);
    }
  }
  if (!clock.wanted.empty()) Ask(clock);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == kTick) {
    OnTick();
    return 0;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool Create(Clock& clock) {
  if (clock.made) return clock.works;
  clock.made = true;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);
  clock.go = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  clock.hwnd =
      CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
  if (!clock.go || !clock.hwnd) return false;
  static Worker worker;  // for as long as the process
  worker = {clock.hwnd, clock.go};
  const HANDLE thread =
      CreateThread(nullptr, kStack, Run, &worker, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
  if (thread) CloseHandle(thread);
  clock.works = thread != nullptr;
  return clock.works;
}

}  // namespace

void FrameClock::Start(HWND hwnd, UINT_PTR id) {
  Clock& clock = TheClock();
  if (!hwnd) return;
  if (!Create(clock)) {
    SetTimer(hwnd, id, kNoCompositorMs, nullptr);
    return;
  }
  const Wanted one{hwnd, id};
  if (std::ranges::find(clock.wanted, one) != clock.wanted.end()) return;
  if (clock.wanted.empty()) {
    clock.last = Ticks();
    Ask(clock);
  }
  clock.wanted.push_back(one);
}

void FrameClock::Stop(HWND hwnd, UINT_PTR id) {
  std::erase(TheClock().wanted, Wanted{hwnd, id});
  if (hwnd) KillTimer(hwnd, id);  // without the thread it is a timer
}

float FrameClock::Seconds() { return TheClock().works ? TheClock().seconds : kTimerSeconds; }

uint64_t FrameClock::frames() { return TheClock().frames; }

int FadedIn(int alpha, float seconds_whole) {
  const float step = 255 * FrameClock::Seconds() / seconds_whole;
  return std::min(255, alpha + std::max(1, static_cast<int>(std::lround(step))));
}

}  // namespace sill
