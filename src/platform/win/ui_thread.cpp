#include "platform/ui_thread.h"

#include <windows.h>

#include <memory>
#include <utility>

namespace sill {
namespace {

constexpr wchar_t kClassName[] = L"SillUiThread";
constexpr UINT kRunTask = WM_APP + 1;
constexpr UINT kLowMemory = WM_APP + 2;

using Task = std::function<void()>;

void PostTo(HWND hwnd, Task task) {
  auto owned = std::make_unique<Task>(std::move(task));
  if (PostMessageW(hwnd, kRunTask, 0, reinterpret_cast<LPARAM>(owned.get()))) {
    static_cast<void>(owned.release());
  }
}

}  // namespace

struct UiThreadWin {
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  static void CALLBACK OnLowMemoryWait(PVOID context, BOOLEAN timed_out);
};

UiThread::UiThread() = default;

UiThread::~UiThread() {
  DisarmLowMemory();
  if (low_memory_) CloseHandle(low_memory_);
  if (!hwnd_) return;
  MSG message;
  while (PeekMessageW(&message, hwnd_, kRunTask, kRunTask, PM_REMOVE)) {
    delete reinterpret_cast<Task*>(message.lParam);
  }
  DestroyWindow(hwnd_);
}

bool UiThread::Create() {
  const HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpfnWndProc = UiThreadWin::WndProc;
  wc.hInstance = instance;
  wc.lpszClassName = kClassName;
  RegisterClassW(&wc);
  hwnd_ = CreateWindowExW(0, kClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance,
                          nullptr);
  if (!hwnd_) return false;
  SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  return true;
}

void UiThread::Post(std::function<void()> task) { PostTo(hwnd_, std::move(task)); }

void UiThread::PostDelayed(uint32_t milliseconds, std::function<void()> task) {
  const UINT_PTR timer = static_cast<UINT_PTR>(next_timer_++);
  delayed_.emplace(timer, std::move(task));
  SetTimer(hwnd_, timer, milliseconds, nullptr);
}

std::function<void(std::function<void()>)> UiThread::Poster() const {
  return [hwnd = hwnd_](std::function<void()> task) { PostTo(hwnd, std::move(task)); };
}

void UiThread::SetLowMemoryCallback(std::function<void()> callback) {
  low_memory_callback_ = std::move(callback);
}

void UiThread::ArmLowMemory() {
  DisarmLowMemory();
  if (!low_memory_) {
    low_memory_ = CreateMemoryResourceNotification(LowMemoryResourceNotification);
  }
  if (!low_memory_) return;
  HANDLE wait = nullptr;
  RegisterWaitForSingleObject(&wait, low_memory_, UiThreadWin::OnLowMemoryWait, hwnd_, INFINITE,
                              WT_EXECUTEONLYONCE);
  wait_ = wait;
}

void UiThread::DisarmLowMemory() {
  if (HANDLE wait = std::exchange(wait_, nullptr)) UnregisterWaitEx(wait, INVALID_HANDLE_VALUE);
}

void CALLBACK UiThreadWin::OnLowMemoryWait(PVOID context, BOOLEAN) {
  PostMessageW(static_cast<HWND>(context), kLowMemory, 0, 0);
}

LRESULT CALLBACK UiThreadWin::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == kRunTask) {
    const std::unique_ptr<Task> task(reinterpret_cast<Task*>(lparam));
    (*task)();
    return 0;
  }
  if (message == WM_TIMER) {
    auto* self = reinterpret_cast<UiThread*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    KillTimer(hwnd, wparam);
    // Out of the map before it runs, as it may ask for another.
    if (auto task = self ? self->delayed_.extract(wparam) : decltype(self->delayed_)::node_type()) {
      task.mapped()();
    }
    return 0;
  }
  if (message == kLowMemory) {
    auto* self = reinterpret_cast<UiThread*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->low_memory_callback_) self->low_memory_callback_();
    return 0;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace sill
