// The UI thread on Linux is the glib default main context: Run() iterates it, and posted tasks,
// delayed tasks and watched fds are all sources of that context, as in Chromium's MessagePumpGlib.
#include "platform/ui_thread.h"

#include <fcntl.h>
#include <glib-unix.h>
#include <glib.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/base64.h"
#include "platform/linux/pressure_seam.h"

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

// Memory pressure: a "some" stall of 150 ms in any 2 s window.
constexpr char kTrigger[] = "some 150000 2000000";

std::string ReadSmallFile(const char* path) {
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return {};
  char buffer[4096];
  const ssize_t count = read(fd, buffer, sizeof buffer);
  close(fd);
  return count > 0 ? std::string(buffer, static_cast<size_t>(count)) : std::string();
}

int OpenTriggered(const std::string& path, const std::string& trigger) {
  const int fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return -1;
  if (write(fd, trigger.data(), trigger.size()) != static_cast<ssize_t>(trigger.size())) {
    close(fd);
    return -1;
  }
  return fd;
}

// Needs Linux 6.4 for an unprivileged trigger; on any failure there is no notice, and no polling.
int OpenPressure() {
  const char* watch = std::getenv("MEMORY_PRESSURE_WATCH");
  const char* write_env = std::getenv("MEMORY_PRESSURE_WRITE");
  std::string trigger(kTrigger, sizeof kTrigger);  // With the NUL, as the kernel docs show.
  if (watch && *watch) {
    // systemd hands us a plain file (/dev/null when it is off, which is watched harmlessly); the
    // FIFO and AF_UNIX variants of its protocol are not supported. No fallback: it chose the file.
    if (write_env && *write_env) {
      const std::string text(write_env);
      const auto decoded = DecodeBase64(std::wstring(text.begin(), text.end()));
      if (!decoded) return -1;
      trigger = *decoded;
    }
    return OpenTriggered(watch, trigger);
  }
  const std::string path = PressurePath(nullptr, ReadSmallFile("/proc/self/cgroup"));
  const int fd = OpenTriggered(path, trigger);
  // The cgroup file may be unreadable (root-owned scope), missing (hybrid layout) or deleted.
  if (fd < 0 && path != "/proc/pressure/memory") {
    return OpenTriggered("/proc/pressure/memory", trigger);
  }
  return fd;
}

}  // namespace

std::string PressurePath(const char* watch_env, std::string_view proc_self_cgroup) {
  if (watch_env && *watch_env) return watch_env;
  while (!proc_self_cgroup.empty()) {
    const size_t end = proc_self_cgroup.find('\n');
    std::string_view line = proc_self_cgroup.substr(0, end);
    proc_self_cgroup.remove_prefix(end == std::string_view::npos ? proc_self_cgroup.size()
                                                                 : end + 1);
    if (!line.starts_with("0::")) continue;
    line.remove_prefix(3);
    // The root cgroup has no memory.pressure; a cgroup v1 system has no "0::" line at all.
    if (line.size() > 1 && line.front() == '/' && line.find("..") == std::string_view::npos) {
      return "/sys/fs/cgroup" + std::string(line) + "/memory.pressure";
    }
    break;
  }
  return "/proc/pressure/memory";
}

namespace pressure_seam {
int (*open_fn)() = OpenPressure;
short events = POLLPRI;
}  // namespace pressure_seam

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
    if (pressure_fd >= 0) close(pressure_fd);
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
  // Stays open across re-arms: the trigger lives as long as the fd.
  int pressure_fd = -1;
  uint64_t pressure_watch = 0;
  guint event_source = 0;
  guint timer_source = 0;
  std::multimap<int64_t, Task> timers;
  std::map<uint64_t, WatchEntry> watches;
  uint64_t next_watch = 1;
  // Shared with running callbacks, which must not touch a destroyed UiThread.
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  std::shared_ptr<std::atomic<bool>> quit = std::make_shared<std::atomic<bool>>(false);
  // The loop that waits instead of Run() and how to end it; `in_loop` is for the UI thread only.
  std::function<void()> loop;
  std::function<void()> loop_quit;
  bool in_loop = false;
  bool loop_quit_called = false;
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

void UiThread::SetLowMemoryCallback(std::function<void()> callback) {
  low_memory_callback_ = std::move(callback);
}

void UiThread::ArmLowMemory() {
  if (!impl_ || impl_->pressure_watch) return;
  if (impl_->pressure_fd < 0) impl_->pressure_fd = pressure_seam::open_fn();
  if (impl_->pressure_fd < 0) return;
  // A PSI event can be lost once if a higher-priority glib source wins the same iteration; it
  // recovers at the next window.
  impl_->pressure_watch =
      Watch(impl_->pressure_fd, pressure_seam::events | POLLERR, [this](short happened) {
        Impl* impl = impl_.get();
        if (happened & (POLLERR | POLLHUP | POLLNVAL)) {
          // The loop drops the source on return; with the fd gone there is no more notice.
          close(impl->pressure_fd);
          impl->pressure_fd = -1;
          impl->pressure_watch = 0;
          return;
        }
        // Disarm first: the callback may arm again.
        Unwatch(impl->pressure_watch);
        impl->pressure_watch = 0;
        const std::function<void()> callback = low_memory_callback_;
        if (callback) callback();
      });
}

void UiThread::Run() {
  if (!impl_) return;
  const std::shared_ptr<bool> alive = impl_->alive;
  const std::shared_ptr<std::atomic<bool>> quit = impl_->quit;
  Impl* const impl = impl_.get();
  while (*alive && !quit->load()) {
    if (impl->loop) {
      const std::function<void()> loop = std::move(impl->loop);
      impl->loop = nullptr;
      impl->in_loop = true;
      impl->loop_quit_called = false;
      loop();
      // A task may have destroyed this object.
      if (!*alive) return;
      impl->in_loop = false;
    } else {
      g_main_context_iteration(nullptr, TRUE);
    }
  }
  // A task may have destroyed this object.
  if (*alive) *quit = false;
}

void UiThread::Quit() {
  if (!impl_) return;
  *impl_->quit = true;
  g_main_context_wakeup(nullptr);
  // Covers a Quit after Run() looked at the flag. A task left over from an earlier Run() finds the
  // flag clear and does nothing.
  Impl* const impl = impl_.get();
  Post([impl] {
    if (!impl->in_loop || impl->loop_quit_called || !impl->quit->load()) return;
    impl->loop_quit_called = true;
    if (impl->loop_quit) impl->loop_quit();
  });
}

void UiThread::RunWith(std::function<void()> run, std::function<void()> quit) {
  if (!impl_) return;
  impl_->loop = std::move(run);
  impl_->loop_quit = std::move(quit);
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
