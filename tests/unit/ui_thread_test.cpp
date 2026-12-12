#include "platform/ui_thread.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <glib.h>
#include <poll.h>
#include <unistd.h>
#endif

#include "test.h"

using namespace sill;

namespace {

using Clock = std::chrono::steady_clock;

// Runs the loop of `ui` until `done()` holds or two seconds pass.
void Pump(UiThread& ui, const std::function<bool()>& done) {
  const auto deadline = Clock::now() + std::chrono::seconds(2);
#ifdef _WIN32
  static_cast<void>(ui);
  while (!done() && Clock::now() < deadline) {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 2, QS_ALLINPUT);
  }
#else
  std::function<void()> poll = [&] {
    if (done() || Clock::now() >= deadline) {
      ui.Quit();
    } else {
      ui.PostDelayed(1, poll);
    }
  };
  ui.Post(poll);
  ui.Run();
#endif
}

}  // namespace

TEST(UiThreadPostRunsInOrder) {
  UiThread ui;
  CHECK(ui.Create());
  std::string order;
  ui.Post([&] { order += 'a'; });
  ui.Post([&] { order += 'b'; });
  ui.Post([&] { order += 'c'; });
  Pump(ui, [&] { return order.size() == 3; });
  CHECK(order == "abc");
}

TEST(UiThreadPostFromAnotherThreadRunsOnTheLoopThread) {
  UiThread ui;
  CHECK(ui.Create());
  const auto loop_thread = std::this_thread::get_id();
  const auto post = ui.Poster();
  bool ran = false;
  bool on_loop_thread = false;
  std::thread worker([&] {
    post([&] {
      on_loop_thread = std::this_thread::get_id() == loop_thread;
      ran = true;
    });
  });
  Pump(ui, [&] { return ran; });
  worker.join();
  CHECK(ran);
  CHECK(on_loop_thread);
}

TEST(UiThreadDelayedRunsInDueOrder) {
  UiThread ui;
  CHECK(ui.Create());
  std::string order;
  ui.PostDelayed(200, [&] { order += 'c'; });
  ui.PostDelayed(10, [&] { order += 'a'; });
#ifdef _WIN32
  // SetTimer does not order timers that expire together.
  Pump(ui, [&] { return order.size() == 2; });
  CHECK(order == "ac");
#else
  ui.PostDelayed(10, [&] { order += 'b'; });
  Pump(ui, [&] { return order.size() == 3; });
  CHECK(order == "abc");
#endif
}

TEST(UiThreadTaskPostedByATaskRunsLater) {
  UiThread ui;
  CHECK(ui.Create());
  std::string order;
  ui.Post([&] {
    order += 'a';
    ui.Post([&] { order += 'c'; });
  });
  ui.Post([&] { order += 'b'; });
  Pump(ui, [&] { return order.size() == 3; });
  CHECK(order == "abc");
}

TEST(UiThreadDropsQueuedTasksAtDestruction) {
  const auto token = std::make_shared<int>(0);
  std::function<void(std::function<void()>)> post;
  bool ran = false;
  {
    UiThread ui;
    CHECK(ui.Create());
    post = ui.Poster();
    ui.Post([token, &ran] { ran = true; });
    ui.PostDelayed(1000, [token, &ran] { ran = true; });
    CHECK(token.use_count() == 3);
  }
  CHECK(!ran);
  CHECK(token.use_count() == 1);
  post([token, &ran] { ran = true; });
  CHECK(!ran);
  CHECK(token.use_count() == 1);
}

#ifndef _WIN32
TEST(UiThreadWatchFiresOnWriteUntilUnwatched) {
  UiThread ui;
  CHECK(ui.Create());
  int fds[2];
  CHECK(pipe(fds) == 0);
  int fired = 0;
  const uint64_t id = ui.Watch(fds[0], POLLIN, [&](short events) {
    CHECK((events & POLLIN) != 0);
    char byte;
    static_cast<void>(read(fds[0], &byte, 1));
    ++fired;
  });
  CHECK(id != 0);
  CHECK(write(fds[1], "x", 1) == 1);
  Pump(ui, [&] { return fired == 1; });
  CHECK(fired == 1);
  ui.Unwatch(id);
  CHECK(write(fds[1], "y", 1) == 1);
  const auto until = Clock::now() + std::chrono::milliseconds(30);
  Pump(ui, [&] { return Clock::now() >= until; });
  CHECK(fired == 1);
  close(fds[0]);
  close(fds[1]);
}
#endif

#ifndef _WIN32
// A second UiThread on the same glib context pumps while the first one is destroyed by its task.
TEST(UiThreadDestroyedByATaskDropsTheRest) {
  UiThread pump;
  CHECK(pump.Create());
  auto victim = std::make_unique<UiThread>();
  CHECK(victim->Create());
  bool second_ran = false;
  victim->Post([&] { victim.reset(); });
  UiThread* raw = victim.get();
  raw->Post([&] { second_ran = true; });
  Pump(pump, [&] { return !victim; });
  const auto until = Clock::now() + std::chrono::milliseconds(30);
  Pump(pump, [&] { return Clock::now() >= until; });
  CHECK(!victim);
  CHECK(!second_ran);
}

TEST(UiThreadDestroyedByADelayedTaskDropsTheRest) {
  UiThread pump;
  CHECK(pump.Create());
  auto victim = std::make_unique<UiThread>();
  CHECK(victim->Create());
  bool second_ran = false;
  victim->PostDelayed(1, [&] { victim.reset(); });
  victim->PostDelayed(2, [&] { second_ran = true; });
  Pump(pump, [&] { return !victim; });
  const auto until = Clock::now() + std::chrono::milliseconds(30);
  Pump(pump, [&] { return Clock::now() >= until; });
  CHECK(!victim);
  CHECK(!second_ran);
}
#endif

#ifndef _WIN32
// A loop over the glib context, as the engine's: iterates until its quit function is called.
struct FakeLoop {
  std::function<void()> Run() {
    return [this] {
      ++entered;
      stopped = false;
      inside = true;
      while (!stopped && !leave) g_main_context_iteration(nullptr, TRUE);
      inside = false;
    };
  }
  std::function<void()> Quit() {
    return [this] {
      ++quit_calls;
      stopped = true;
    };
  }

  int entered = 0;
  int quit_calls = 0;
  bool inside = false;
  bool stopped = false;
  bool leave = false;  // makes the loop return by itself
};

TEST(UiThreadRunWithRunsTasksInsideTheLoopAndQuitEndsIt) {
  UiThread ui;
  CHECK(ui.Create());
  FakeLoop loop;
  bool posted_inside = false;
  bool delayed_inside = false;
  ui.Post([&] {
    ui.RunWith(loop.Run(), loop.Quit());
    ui.Post([&] { posted_inside = loop.inside; });
    ui.PostDelayed(5, [&] {
      delayed_inside = loop.inside;
      ui.Quit();
    });
  });
  ui.PostDelayed(2000, [&] { ui.Quit(); });  // against a hang
  ui.Run();
  CHECK(loop.entered == 1);
  CHECK(posted_inside);
  CHECK(delayed_inside);
  CHECK(loop.quit_calls == 1);
  CHECK(!loop.inside);
}

TEST(UiThreadRunWithEndsOnQuitFromAnotherThread) {
  UiThread ui;
  CHECK(ui.Create());
  FakeLoop loop;
  ui.RunWith(loop.Run(), loop.Quit());
  ui.PostDelayed(2000, [&] { ui.Quit(); });  // against a hang
  std::thread other([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ui.Quit();
  });
  const auto start = Clock::now();
  ui.Run();
  other.join();
  CHECK(loop.entered == 1);
  CHECK(loop.quit_calls == 1);
  CHECK(Clock::now() - start < std::chrono::seconds(1));
}

TEST(UiThreadRunWithGoesBackToIteratingWhenTheLoopReturns) {
  UiThread ui;
  CHECK(ui.Create());
  FakeLoop loop;
  bool after = false;
  ui.RunWith(loop.Run(), loop.Quit());
  ui.PostDelayed(5, [&] { loop.leave = true; });
  ui.PostDelayed(30, [&] {
    after = !loop.inside;
    ui.Quit();
  });
  ui.PostDelayed(2000, [&] { ui.Quit(); });  // against a hang
  ui.Run();
  CHECK(loop.entered == 1);
  CHECK(after);
  CHECK(loop.quit_calls == 0);
}

TEST(UiThreadQuitBeforeTheLoopStartsNeverEntersIt) {
  UiThread ui;
  CHECK(ui.Create());
  FakeLoop loop;
  ui.RunWith(loop.Run(), loop.Quit());
  ui.Quit();
  ui.Run();
  CHECK(loop.entered == 0);
}

TEST(UiThreadLeftOverQuitDoesNotEndALaterLoop) {
  UiThread ui;
  CHECK(ui.Create());
  ui.Quit();
  ui.Run();  // ends at once, the task of the Quit is still queued
  FakeLoop loop;
  bool delayed_ran = false;
  bool ended_early = false;
  ui.RunWith(loop.Run(), [&] {
    ended_early = ended_early || !delayed_ran;
    loop.stopped = true;
  });
  ui.PostDelayed(30, [&] {
    delayed_ran = true;
    ui.Quit();
  });
  ui.PostDelayed(2000, [&] { ui.Quit(); });  // against a hang
  ui.Run();
  CHECK(loop.entered == 1);
  CHECK(delayed_ran);
  CHECK(!ended_early);
}
#endif

#ifndef _WIN32
#include "platform/linux/pressure_seam.h"

TEST(PressurePathPicksTheSource) {
  CHECK(PressurePath("/run/x/memory.pressure", "0::/a.slice\n") == "/run/x/memory.pressure");
  CHECK(PressurePath(nullptr, "0::/user.slice/x.scope\n") ==
        "/sys/fs/cgroup/user.slice/x.scope/memory.pressure");
  CHECK(PressurePath("", "12:memory:/a\n0::/b.scope\n") ==
        "/sys/fs/cgroup/b.scope/memory.pressure");
  CHECK(PressurePath(nullptr, "0::/\n") == "/proc/pressure/memory");
  CHECK(PressurePath(nullptr, "4:memory:/a\n1:name=x:/b\n") == "/proc/pressure/memory");
  CHECK(PressurePath(nullptr, "0::/../x\n") == "/proc/pressure/memory");
  CHECK(PressurePath(nullptr, "") == "/proc/pressure/memory");
}

namespace {
int pressure_pipe[2] = {-1, -1};
int OpenPipe() { return pressure_pipe[0]; }
}  // namespace

// A pipe cannot raise POLLPRI, so the seam watches POLLIN: this proves the disarm and re-arm
// contract, not the kernel trigger.
TEST(UiThreadLowMemoryFiresOncePerArm) {
  CHECK(pipe(pressure_pipe) == 0);
  CHECK(write(pressure_pipe[1], "x", 1) == 1);
  const auto saved_open = pressure_seam::open_fn;
  const short saved_events = pressure_seam::events;
  pressure_seam::open_fn = OpenPipe;
  pressure_seam::events = POLLIN;
  {
    UiThread ui;
    CHECK(ui.Create());
    int fired = 0;
    ui.SetLowMemoryCallback([&] { ++fired; });
    ui.ArmLowMemory();
    Pump(ui, [&] { return fired > 0; });
    CHECK(fired == 1);
    // Still readable, but disarmed: a few more turns of the loop change nothing.
    int spins = 0;
    Pump(ui, [&] { return ++spins > 10; });
    CHECK(fired == 1);
    ui.ArmLowMemory();
    Pump(ui, [&] { return fired > 1; });
    CHECK(fired == 2);
  }
  pressure_seam::open_fn = saved_open;
  pressure_seam::events = saved_events;
  close(pressure_pipe[1]);
}

TEST(UiThreadLowMemoryCallbackMayArmAgain) {
  CHECK(pipe(pressure_pipe) == 0);
  CHECK(write(pressure_pipe[1], "x", 1) == 1);
  const auto saved_open = pressure_seam::open_fn;
  const short saved_events = pressure_seam::events;
  pressure_seam::open_fn = OpenPipe;
  pressure_seam::events = POLLIN;
  {
    UiThread ui;
    CHECK(ui.Create());
    int fired = 0;
    ui.SetLowMemoryCallback([&] {
      if (++fired < 3) ui.ArmLowMemory();
    });
    ui.ArmLowMemory();
    Pump(ui, [&] { return fired >= 3; });
    CHECK(fired == 3);
    int spins = 0;
    Pump(ui, [&] { return ++spins > 10; });
    CHECK(fired == 3);
  }
  pressure_seam::open_fn = saved_open;
  pressure_seam::events = saved_events;
  close(pressure_pipe[1]);
}

TEST(UiThreadLowMemoryHangupClosesTheFdWithoutCallback) {
  CHECK(pipe(pressure_pipe) == 0);
  const int read_end = pressure_pipe[0];
  const auto saved_open = pressure_seam::open_fn;
  const short saved_events = pressure_seam::events;
  pressure_seam::open_fn = OpenPipe;
  pressure_seam::events = POLLIN;
  {
    UiThread ui;
    CHECK(ui.Create());
    int fired = 0;
    ui.SetLowMemoryCallback([&] { ++fired; });
    ui.ArmLowMemory();
    close(pressure_pipe[1]);
    int spins = 0;
    Pump(ui, [&] { return ++spins > 10 || fcntl(read_end, F_GETFD) < 0; });
    CHECK(fired == 0);
    CHECK(fcntl(read_end, F_GETFD) < 0);
  }
  pressure_seam::open_fn = saved_open;
  pressure_seam::events = saved_events;
}
#endif
