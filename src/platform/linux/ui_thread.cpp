// The UI thread on Linux is the glib default main context: Run() iterates it, and posted tasks,
// delayed tasks and watched fds are all sources of that context, as in Chromium's MessagePumpGlib.
#include "platform/ui_thread.h"

#include <glib-unix.h>
#include <glib.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <atomic>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace sill {
namespace {

using Task = std::function<void()>;

int64_t NowNanoseconds() {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec;
}

// Shared with every Poster, so a Poster that outlives the UiThread finds `closed` set and does
// nothing; the fd lives as long as the last owner.
struct Queue {
  ~Queue() {
    if (event_fd >= 0) close(event_fd);
  }

  std::mutex mutex;
  std::vector<Task> tasks;
  bool closed = false;
  int event_fd = -1;
};

void PostTo(const std::shared_ptr<Queue>& queue, Task task) {
  if (!queue) return;
  {
    const std::lock_guard<std::mutex> lock(queue->mutex);
    if (!queue->closed) {
      queue->tasks.push_back(std::move(task));
      const uint64_t one = 1;
      // A full counter or a signal changes nothing: the fd is already readable.
      static_cast<void>(write(queue->event_fd, &one, sizeof one));
      return;
    }
  }
  // Closed: `task` is destroyed here, outside the lock.
}

}  // namespace

struct UiThread::Impl {
  struct WatchEntry {
    guint source = 0;
    std::shared_ptr<std::function<void(short)>> callback;
  };

  ~Impl() {
    *alive = false;
    for (const guint source : {event_source, timer_source}) {
      if (source) g_source_remove(source);
    }
    for (auto& [id, entry] : watches) g_source_remove(entry.source);
    // Task destructors run with nothing left that could be reached from them.
    std::vector<Task> dropped;
    {
      const std::lock_guard<std::mutex> lock(queue->mutex);
      queue->closed = true;
      dropped.swap(queue->tasks);
    }
    auto watches_dropped = std::move(watches);
    auto timers_dropped = std::move(timers);
    if (timer_fd >= 0) close(timer_fd);
  }

  void ArmTimer() {
    itimerspec spec{};
    if (!timers.empty()) {
      const int64_t due = timers.begin()->first;
      spec.it_value.tv_sec = due / 1'000'000'000;
      spec.it_value.tv_nsec = due % 1'000'000'000;
    }
    timerfd_settime(timer_fd, TFD_TIMER_ABSTIME, &spec, nullptr);
  }

  static gboolean OnEvent(gint fd, GIOCondition, gpointer data) {
    auto* self = static_cast<Impl*>(data);
    uint64_t count = 0;
    // Read before swapping: a task posted after the swap re-arms the fd for the next iteration.
    static_cast<void>(read(fd, &count, sizeof count));
    std::vector<Task> batch;
    {
      const std::lock_guard<std::mutex> lock(self->queue->mutex);
      batch.swap(self->queue->tasks);
    }
    const std::shared_ptr<bool> alive = self->alive;
    for (Task& task : batch) {
      task();
      // A task may destroy the UiThread; the rest of the batch is dropped with `batch`.
      if (!*alive) return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
  }

  static gboolean OnTimer(gint fd, GIOCondition, gpointer data) {
    auto* self = static_cast<Impl*>(data);
    uint64_t expirations = 0;
    static_cast<void>(read(fd, &expirations, sizeof expirations));
    const int64_t now = NowNanoseconds();
    const std::shared_ptr<bool> alive = self->alive;
    // Out of the map before it runs, as it may ask for another; those wait for the next round.
    while (!self->timers.empty() && self->timers.begin()->first <= now) {
      auto node = self->timers.extract(self->timers.begin());
      node.mapped()();
      if (!*alive) return G_SOURCE_REMOVE;
    }
    self->ArmTimer();
    return G_SOURCE_CONTINUE;
  }

  struct WatchData {
    Impl* impl;
    uint64_t id;
  };

  static gboolean OnWatch(gint, GIOCondition condition, gpointer data) {
    const auto* watch = static_cast<WatchData*>(data);
    Impl* self = watch->impl;
    const uint64_t id = watch->id;
    const auto it = self->watches.find(id);
    if (it == self->watches.end()) return G_SOURCE_REMOVE;
    // Held across the call, as the callback may Unwatch itself.
    const std::shared_ptr<std::function<void(short)>> callback = it->second.callback;
    const std::shared_ptr<bool> alive = self->alive;
    (*callback)(static_cast<short>(condition));
    if (!*alive) return G_SOURCE_REMOVE;
    if (condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
      // The source goes away by returning false below.
      self->watches.erase(id);
      return G_SOURCE_REMOVE;
    }
    return self->watches.contains(id) ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
  }

  std::shared_ptr<Queue> queue = std::make_shared<Queue>();
  int timer_fd = -1;
  guint event_source = 0;
  guint timer_source = 0;
  std::multimap<int64_t, Task> timers;
  std::map<uint64_t, WatchEntry> watches;
  uint64_t next_watch = 1;
  // Shared with running callbacks, which must not touch a destroyed UiThread.
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  std::shared_ptr<std::atomic<bool>> quit = std::make_shared<std::atomic<bool>>(false);
};

UiThread::UiThread() = default;

UiThread::~UiThread() = default;

bool UiThread::Create() {
  if (impl_) return true;
  auto impl = std::make_unique<Impl>();
  impl->queue->event_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  impl->timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
  if (impl->queue->event_fd < 0 || impl->timer_fd < 0) {
    if (impl->timer_fd >= 0) close(impl->timer_fd);
    impl->timer_fd = -1;
    return false;
  }
  // Same priority, so within one iteration the posted tasks are dispatched before the timers.
  impl->event_source = g_unix_fd_add(impl->queue->event_fd, G_IO_IN, Impl::OnEvent, impl.get());
  impl->timer_source = g_unix_fd_add(impl->timer_fd, G_IO_IN, Impl::OnTimer, impl.get());
  impl_ = std::move(impl);
  return true;
}

void UiThread::Post(std::function<void()> task) {
  if (impl_) PostTo(impl_->queue, std::move(task));
}

void UiThread::PostDelayed(uint32_t milliseconds, std::function<void()> task) {
  if (!impl_) return;
  impl_->timers.emplace(NowNanoseconds() + static_cast<int64_t>(milliseconds) * 1'000'000,
                        std::move(task));
  impl_->ArmTimer();
}

std::function<void(std::function<void()>)> UiThread::Poster() const {
  return [queue = impl_ ? impl_->queue : nullptr](std::function<void()> task) {
    PostTo(queue, std::move(task));
  };
}

// Memory pressure (PSI) is wired in a later step; for now the callback is only kept.
void UiThread::SetLowMemoryCallback(std::function<void()> callback) {
  low_memory_callback_ = std::move(callback);
}

void UiThread::ArmLowMemory() {}

void UiThread::Run() {
  if (!impl_) return;
  const std::shared_ptr<bool> alive = impl_->alive;
  const std::shared_ptr<std::atomic<bool>> quit = impl_->quit;
  while (*alive && !quit->load()) g_main_context_iteration(nullptr, TRUE);
  // A task may have destroyed this object.
  if (*alive) *quit = false;
}

void UiThread::Quit() {
  if (!impl_) return;
  *impl_->quit = true;
  g_main_context_wakeup(nullptr);
}

uint64_t UiThread::Watch(int fd, short events, std::function<void(short)> callback) {
  if (!impl_ || fd < 0) return 0;
  const uint64_t id = impl_->next_watch++;
  auto* data = new Impl::WatchData{impl_.get(), id};
  const guint source = g_unix_fd_add_full(
      G_PRIORITY_DEFAULT, fd, static_cast<GIOCondition>(events), Impl::OnWatch, data,
      [](gpointer pointer) { delete static_cast<Impl::WatchData*>(pointer); });
  impl_->watches[id] = {source, std::make_shared<std::function<void(short)>>(std::move(callback))};
  return id;
}

void UiThread::Unwatch(uint64_t id) {
  if (!impl_) return;
  const auto it = impl_->watches.find(id);
  if (it == impl_->watches.end()) return;
  const guint source = it->second.source;
  impl_->watches.erase(it);
  g_source_remove(source);
}

}  // namespace sill
