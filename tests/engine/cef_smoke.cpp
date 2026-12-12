// Starts the CEF engine in a window of its own and checks the parts a page needs: loading,
// title and address, bounds, history, tasks while the engine's loop runs, closing, and that no
// process is left. Linux only; usage: cef_smoke [--style=chrome|alloy] [--log]. Every failure says
// what was seen.
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/utf.h"
#include "engine/cef/engine_controller.h"
#include "engine/cef/environment.h"
#include "engine/cef/quiet_delegate.h"
#include "engine/cef/tab_view.h"
#include "platform/ui_thread.h"

// Last: Xlib defines macros with common names.
#include <X11/Xlib.h>

namespace sill {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kStepLimit = std::chrono::seconds(30);
constexpr TabId kTab = 1;

std::string Format(const char* format, ...) __attribute__((format(printf, 1, 2)));

std::string Format(const char* format, ...) {
  va_list args;
  va_start(args, format);
  char buffer[1024];
  vsnprintf(buffer, sizeof buffer, format, args);
  va_end(args);
  return buffer;
}

struct Process {
  int pid = 0;
  int parent = 0;
  char state = '?';
  std::string name;
};

std::map<int, Process> ReadProcesses() {
  std::map<int, Process> all;
  std::error_code error;
  std::filesystem::directory_iterator iterator("/proc", error);
  for (; !error && iterator != std::filesystem::directory_iterator(); iterator.increment(error)) {
    const std::filesystem::directory_entry& entry = *iterator;
    const std::string name = entry.path().filename().string();
    if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos) continue;
    std::ifstream stat(entry.path() / "stat");
    std::string line;
    std::getline(stat, line);
    // "pid (name) state ppid ...", the name may hold spaces and brackets.
    const size_t open = line.find('(');
    const size_t close = line.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close + 4 > line.size()) {
      continue;
    }
    Process process;
    process.pid = std::atoi(name.c_str());
    process.name = line.substr(open + 1, close - open - 1);
    process.state = line[close + 2];
    process.parent = std::atoi(line.c_str() + close + 4);
    all[process.pid] = process;
  }
  return all;
}

// Every process below this one, whoever is the parent now: this one is the reaper of orphans.
std::vector<Process> Descendants() {
  const std::map<int, Process> all = ReadProcesses();
  std::vector<Process> found;
  std::vector<int> queue = {static_cast<int>(getpid())};
  for (size_t i = 0; i < queue.size(); ++i) {
    for (const auto& [pid, process] : all) {
      if (process.parent == queue[i]) {
        queue.push_back(pid);
        found.push_back(process);
      }
    }
  }
  return found;
}

std::string Describe(const std::vector<Process>& processes) {
  std::string text;
  for (const Process& process : processes) {
    text += Format("%s%d %s (%c)", text.empty() ? "" : ", ", process.pid, process.name.c_str(),
                   process.state);
  }
  return text.empty() ? "none" : text;
}

double Seconds() {
  static const Clock::time_point start = Clock::now();
  return std::chrono::duration<double>(Clock::now() - start).count();
}

// What the page said, with a line for each call.
class SmokeDelegate final : public QuietDelegate {
 public:
  void Reset() {
    title.clear();
    url.clear();
    loading = 0;
    loaded = 0;
    loaded_ok = false;
    error_content = false;
    blank = false;
  }

  void OnViewTitle(TabId, std::wstring text) override {
    std::printf("  [%6.2fs] title \"%s\"\n", Seconds(), ToUtf8(text).c_str());
    title = std::move(text);
  }
  void OnViewUrl(TabId, std::wstring text) override {
    std::printf("  [%6.2fs] url %s\n", Seconds(), ToUtf8(text).c_str());
    if (text == L"about:blank") blank = true;
    url = std::move(text);
  }
  void OnViewLoading(TabId) override {
    std::printf("  [%6.2fs] loading\n", Seconds());
    ++loading;
  }
  void OnViewContent(TabId, std::wstring text, bool error) override {
    std::printf("  [%6.2fs] content %s%s\n", Seconds(), ToUtf8(text).c_str(),
                error ? " (error page)" : "");
    if (error) error_content = true;
    if (text == L"about:blank") blank = true;
  }
  void OnViewLoaded(TabId, bool ok) override {
    std::printf("  [%6.2fs] loaded %s\n", Seconds(), ok ? "ok" : "with an error");
    ++loaded;
    loaded_ok = ok;
  }
  void OnViewHistory(TabId) override { std::printf("  [%6.2fs] history\n", Seconds()); }
  void OnViewFocused() override { std::printf("  [%6.2fs] focused\n", Seconds()); }

  std::wstring title;
  std::wstring url;
  int loading = 0;
  int loaded = 0;
  bool loaded_ok = false;
  bool error_content = false;
  bool blank = false;  // the about:blank of the creation was told
};

enum class Verdict { kWaiting, kOk, kFail };

struct ChildWindow {
  Window id = 0;
  int x = 0;
  int y = 0;
  unsigned width = 0;
  unsigned height = 0;
  bool viewable = false;
};

class Smoke {
 public:
  Smoke(EngineStyle style, bool log) : style_(style), log_(log) {}

  int Run();

 private:
  struct Step {
    const char* name;
    void (Smoke::*begin)();
    Verdict (Smoke::*poll)();
  };

  bool OpenDisplay();
  bool WritePages();
  std::vector<ChildWindow> Children();
  bool DeleteRequested();
  std::wstring PageUrl(const char* name) const;
  Verdict Settled(const std::wstring& title, const std::wstring& url, const char* what);

  void Begin1();
  Verdict Poll1();
  void Begin2();
  Verdict Poll2();
  void Begin3();
  Verdict Poll3();
  void Begin4();
  Verdict Poll4();
  void Begin5();
  Verdict Poll5();
  void Begin6();
  Verdict Poll6();

  void Tick();
  void BeginStep();
  void Finish();
  Verdict CheckBounds(const Rect& wanted);

  EngineStyle style_;
  bool log_;
  UiThread ui_;
  Display* display_ = nullptr;
  Window top_ = 0;
  Atom wm_protocols_ = 0;
  Atom wm_delete_ = 0;
  bool delete_requested_ = false;
  std::filesystem::path root_;
  SmokeDelegate delegate_;
  std::unique_ptr<Environment> environment_;
  std::unique_ptr<TabView> view_;
  bool made_ = false;
  bool made_failed_ = false;
  std::string detail_;
  int phase_ = 0;
  bool engine_stopped_ = false;
  Clock::time_point stopped_at_;
  bool posted_ran_ = false;
  bool delayed_ran_ = false;
  std::vector<Step> steps_;
  size_t index_ = 0;
  Clock::time_point step_start_;
  bool all_ok_ = true;
  bool finished_ = false;
};

bool Smoke::OpenDisplay() {
  display_ = XOpenDisplay(nullptr);
  if (!display_) {
    const char* name = std::getenv("DISPLAY");
    std::printf("FAIL setup: cannot open the X display (DISPLAY=%s)\n", name ? name : "unset");
    return false;
  }
  top_ = XCreateSimpleWindow(display_, DefaultRootWindow(display_), 0, 0, 1000, 700, 0, 0,
                             WhitePixel(display_, DefaultScreen(display_)));
  wm_protocols_ = XInternAtom(display_, "WM_PROTOCOLS", False);
  wm_delete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(display_, top_, &wm_delete_, 1);
  XStoreName(display_, top_, "cef_smoke");
  XMapWindow(display_, top_);
  XSync(display_, False);
  return true;
}

bool Smoke::WritePages() {
  char pattern[] = "/tmp/sill-cef-smoke-XXXXXX";
  if (!mkdtemp(pattern)) {
    std::printf("FAIL setup: cannot make a folder in /tmp: %s\n", std::strerror(errno));
    return false;
  }
  root_ = pattern;
  std::error_code error;
  std::filesystem::create_directories(root_ / "pages", error);
  const struct {
    const char* file;
    const char* title;
  } pages[] = {{"one.html", "one"}, {"two.html", "two"}};
  for (const auto& page : pages) {
    std::ofstream out(root_ / "pages" / page.file);
    out << "<!doctype html><html><head><title>" << page.title
        << "</title><script>const name = document.title;"
        << "onresize = () => { document.title = name + ' ' + innerWidth; };</script>"
        << "</head><body><p><a href=\"#\">a link to nothing</a></p></body></html>\n";
    if (!out) {
      std::printf("FAIL setup: cannot write %s\n", (root_ / "pages" / page.file).c_str());
      return false;
    }
  }
  return true;
}

std::wstring Smoke::PageUrl(const char* name) const {
  return FromUtf8("file://" + (root_ / "pages" / name).string());
}

std::vector<ChildWindow> Smoke::Children() {
  std::vector<ChildWindow> found;
  XSync(display_, False);
  Window root = 0;
  Window parent = 0;
  Window* children = nullptr;
  unsigned count = 0;
  if (!XQueryTree(display_, top_, &root, &parent, &children, &count)) return found;
  for (unsigned i = 0; i < count; ++i) {
    XWindowAttributes attributes;
    if (!XGetWindowAttributes(display_, children[i], &attributes)) continue;
    ChildWindow window;
    window.id = children[i];
    window.x = attributes.x;
    window.y = attributes.y;
    window.width = static_cast<unsigned>(attributes.width);
    window.height = static_cast<unsigned>(attributes.height);
    window.viewable = attributes.map_state == IsViewable;
    found.push_back(window);
  }
  if (children) XFree(children);
  return found;
}

bool Smoke::DeleteRequested() {
  XSync(display_, False);
  while (XPending(display_) > 0) {
    XEvent event;
    XNextEvent(display_, &event);
    if (event.type == ClientMessage && event.xclient.message_type == wm_protocols_ &&
        static_cast<Atom>(event.xclient.data.l[0]) == wm_delete_) {
      delete_requested_ = true;
    }
  }
  return delete_requested_;
}

// Step 1: the engine does not exist before the first view.
void Smoke::Begin1() {}

Verdict Smoke::Poll1() {
  const std::vector<Process> children = Descendants();
  if (IsEngineStarting() || !children.empty()) {
    detail_ = Format("IsEngineStarting() is %s, child processes: %s",
                     IsEngineStarting() ? "true" : "false", Describe(children).c_str());
    return Verdict::kFail;
  }
  detail_ = "no child process, IsEngineStarting() false";
  return Verdict::kOk;
}

// Step 2: a page loads, with its title and address.
void Smoke::Begin2() {
  delegate_.Reset();
  environment_->MakeView(
      top_, Rect{0, 0, 800, 600}, [this](std::unique_ptr<EngineController> controller) {
        if (!controller) {
          made_failed_ = true;
          return;
        }
        std::printf("  [%6.2fs] view made\n", Seconds());
        view_ = std::make_unique<TabView>(kTab, std::move(controller), &delegate_);
        made_ = true;
        if (!view_->valid()) return;
        view_->Navigate(PageUrl("one.html"));
      });
  std::printf("  [%6.2fs] MakeView asked, IsEngineStarting() %s\n", Seconds(),
              IsEngineStarting() ? "true" : "false");
}

Verdict Smoke::Settled(const std::wstring& title, const std::wstring& url, const char* what) {
  detail_ = Format(
      "%s: title \"%s\" (want \"%s\"), url %s (want %s), loading %d, loaded %d times, last %s%s%s",
      what, ToUtf8(delegate_.title).c_str(), ToUtf8(title).c_str(), ToUtf8(delegate_.url).c_str(),
      ToUtf8(url).c_str(), delegate_.loading, delegate_.loaded,
      delegate_.loaded_ok ? "ok" : "not ok",
      delegate_.error_content ? ", an error page was told" : "",
      delegate_.blank ? ", about:blank was told" : "");
  if (delegate_.blank || delegate_.loading > 1 || delegate_.loaded > 1) return Verdict::kFail;
  if (delegate_.loaded > 0 && !delegate_.loaded_ok) return Verdict::kFail;
  if (delegate_.loaded > 0 && delegate_.title.starts_with(title) && delegate_.url == url) {
    return Verdict::kOk;
  }
  return Verdict::kWaiting;
}

Verdict Smoke::Poll2() {
  if (made_failed_) {
    detail_ = "MakeView gave no view (the engine did not start or the browser was not created)";
    return Verdict::kFail;
  }
  if (!made_) {
    detail_ = Format("no view yet, IsEngineStarting() %s", IsEngineStarting() ? "true" : "false");
    return Verdict::kWaiting;
  }
  if (!view_->valid()) {
    detail_ = "the view came without a usable browser";
    return Verdict::kFail;
  }
  const Verdict verdict = Settled(L"one", PageUrl("one.html"), "first page");
  if (verdict == Verdict::kOk && view_->CanGoBack()) {
    detail_ += ", but CanGoBack() is true on the first page";
    return Verdict::kFail;
  }
  return verdict;
}

// Step 3: the browser's window is a child of ours, at the bounds asked, also after SetBounds.
void Smoke::Begin3() {
  phase_ = 0;
  view_->Show(Rect{20, 30, 820, 630});
}

Verdict Smoke::CheckBounds(const Rect& wanted) {
  const std::vector<ChildWindow> children = Children();
  detail_ = Format("wanted x=%d y=%d %dx%d in our window, children of it:", wanted.left, wanted.top,
                   wanted.width(), wanted.height());
  for (const ChildWindow& child : children) {
    detail_ += Format(" [0x%lx x=%d y=%d %ux%u %s]", child.id, child.x, child.y, child.width,
                      child.height, child.viewable ? "viewable" : "not viewable");
    if (child.x == wanted.left && child.y == wanted.top &&
        child.width == static_cast<unsigned>(wanted.width()) &&
        child.height == static_cast<unsigned>(wanted.height()) && child.viewable) {
      return Verdict::kOk;
    }
  }
  if (children.empty()) detail_ += " none";
  return Verdict::kWaiting;
}

Verdict Smoke::Poll3() {
  if (phase_ == 0) {
    if (CheckBounds(Rect{20, 30, 820, 630}) != Verdict::kOk) return Verdict::kWaiting;
    std::printf("  [%6.2fs] bounds as asked, now SetBounds\n", Seconds());
    view_->SetBounds(Rect{40, 50, 540, 450});
    phase_ = 1;
  }
  const Verdict verdict = CheckBounds(Rect{40, 50, 540, 450});
  // The page itself must have the size too, not just the window around it.
  if (verdict != Verdict::kOk || delegate_.title == L"one 500") return verdict;
  detail_ += Format(", the page says \"%s\" (want \"one 500\")", ToUtf8(delegate_.title).c_str());
  return Verdict::kWaiting;
}

// Step 4: a second page, back, forward, and a page that fails.
void Smoke::Begin4() {
  phase_ = 0;
  delegate_.Reset();
  view_->Navigate(PageUrl("two.html"));
}

Verdict Smoke::Poll4() {
  if (phase_ == 0) {
    const Verdict verdict = Settled(L"two", PageUrl("two.html"), "second page");
    if (verdict != Verdict::kOk) return verdict;
    if (!view_->CanGoBack()) {
      detail_ = "second page loaded but CanGoBack() is false";
      return Verdict::kFail;
    }
    std::printf("  [%6.2fs] second page loaded, now GoBack\n", Seconds());
    delegate_.Reset();
    view_->GoBack();
    phase_ = 1;
  }
  if (phase_ == 1) {
    const Verdict verdict = Settled(L"one", PageUrl("one.html"), "after GoBack");
    if (verdict != Verdict::kOk) return verdict;
    if (!view_->CanGoForward()) {
      detail_ += ", but CanGoForward() is false";
      return Verdict::kFail;
    }
    std::printf("  [%6.2fs] first page again, now GoForward\n", Seconds());
    delegate_.Reset();
    view_->GoForward();
    phase_ = 2;
  }
  if (phase_ == 2) {
    // The title did not change since the page was left, and must be told all the same.
    const Verdict verdict = Settled(L"two", PageUrl("two.html"), "after GoForward");
    if (verdict != Verdict::kOk) return verdict;
    std::printf("  [%6.2fs] second page again, now a file that is not there\n", Seconds());
    delegate_.Reset();
    view_->Navigate(PageUrl("missing.html"));
    phase_ = 3;
  }
  detail_ = Format("missing page: url %s, loading %d, loaded %d times, last %s, error page %s",
                   ToUtf8(delegate_.url).c_str(), delegate_.loading, delegate_.loaded,
                   delegate_.loaded_ok ? "ok" : "not ok", delegate_.error_content ? "told" : "no");
  if (delegate_.loaded == 0) return Verdict::kWaiting;
  return delegate_.loaded == 1 && !delegate_.loaded_ok && delegate_.error_content &&
                 delegate_.url == PageUrl("missing.html")
             ? Verdict::kOk
             : Verdict::kFail;
}

// Step 5: tasks run with the engine up.
void Smoke::Begin5() {
  posted_ran_ = false;
  delayed_ran_ = false;
  ui_.Post([this] { posted_ran_ = true; });
  ui_.PostDelayed(50, [this] { delayed_ran_ = true; });
}

Verdict Smoke::Poll5() {
  detail_ = Format("posted task %s, delayed task %s", posted_ran_ ? "ran" : "did not run",
                   delayed_ran_ ? "ran" : "did not run");
  return posted_ran_ && delayed_ran_ ? Verdict::kOk : Verdict::kWaiting;
}

// Step 6: the view goes, the engine stops, and our window is left alone.
void Smoke::Begin6() {
  phase_ = 0;
  engine_stopped_ = false;
  view_.reset();
  environment_->Stop([this] {
    std::printf("  [%6.2fs] stopped\n", Seconds());
    engine_stopped_ = true;
    stopped_at_ = Clock::now();
  });
}

Verdict Smoke::Poll6() {
  if (!engine_stopped_) {
    detail_ = "Stop() has not called back: a browser did not reach OnBeforeClose";
    return Verdict::kWaiting;
  }
  if (DeleteRequested()) {
    detail_ = "our top-level window was sent WM_DELETE_WINDOW";
    return Verdict::kFail;
  }
  if (Clock::now() - stopped_at_ < std::chrono::milliseconds(500)) return Verdict::kWaiting;
  detail_ = "stopped, no WM_DELETE_WINDOW to our window";
  return Verdict::kOk;
}

void Smoke::BeginStep() {
  step_start_ = Clock::now();
  detail_.clear();
  std::printf("step %zu: %s\n", index_ + 1, steps_[index_].name);
  (this->*steps_[index_].begin)();
}

void Smoke::Finish() {
  if (finished_) return;
  finished_ = true;
  // Close what is left, so the engine can end; the loop ends when that is done or after a while.
  view_.reset();
  environment_->Stop([this] { ui_.Quit(); });
  ui_.PostDelayed(10000, [this] { ui_.Quit(); });
}

void Smoke::Tick() {
  if (finished_) return;
  Verdict verdict = (this->*steps_[index_].poll)();
  if (verdict == Verdict::kWaiting && Clock::now() - step_start_ > kStepLimit) {
    detail_ += " (gave up after 30 s)";
    verdict = Verdict::kFail;
  }
  if (verdict == Verdict::kWaiting) {
    ui_.PostDelayed(20, [this] { Tick(); });
    return;
  }
  std::printf("%s %zu %s: %s\n", verdict == Verdict::kOk ? "ok  " : "FAIL", index_ + 1,
              steps_[index_].name, detail_.c_str());
  if (verdict == Verdict::kFail) {
    all_ok_ = false;
    Finish();
    return;
  }
  if (++index_ == steps_.size()) {
    // The engine was stopped by the last step: only the loop is left.
    finished_ = true;
    ui_.Quit();
    return;
  }
  BeginStep();
  ui_.Post([this] { Tick(); });
}

int Smoke::Run() {
  if (!ui_.Create()) {
    std::printf("FAIL setup: UiThread::Create failed\n");
    return 1;
  }
  if (!OpenDisplay() || !WritePages()) return 1;
  std::printf("engine style: %s, folder %s\n", style_ == EngineStyle::kAlloy ? "alloy" : "chrome",
              root_.c_str());
  Environment::Config config;
  config.ui = &ui_;
  config.user_data_dir = FromUtf8((root_ / "data").string());
  config.switches = {"password-store=basic"};  // no keyring in CI
  config.log = log_;
  config.style = style_;
  environment_ = std::make_unique<Environment>(std::move(config));

  steps_ = {
      {"engine not started before the first view", &Smoke::Begin1, &Smoke::Poll1},
      {"page loads, with title and address", &Smoke::Begin2, &Smoke::Poll2},
      {"browser window is our child, at the bounds asked", &Smoke::Begin3, &Smoke::Poll3},
      {"second page, back, forward, a missing page", &Smoke::Begin4, &Smoke::Poll4},
      {"posted and delayed tasks run with the engine up", &Smoke::Begin5, &Smoke::Poll5},
      {"view destroyed, Stop calls back, our window left alone", &Smoke::Begin6, &Smoke::Poll6},
  };
  index_ = 0;
  ui_.Post([this] {
    BeginStep();
    Tick();
  });
  ui_.Run();

  // Step 7: the engine ends and leaves nothing.
  std::printf("step 7: Run returned, Shutdown\n");
  view_.reset();
  environment_.reset();
  std::printf("ok   7 Shutdown returned\n");
  if (display_) XCloseDisplay(display_);
  std::error_code error;
  if (!root_.empty()) std::filesystem::remove_all(root_, error);
  return all_ok_ ? 0 : 1;
}

// Waits for the process that runs the steps, then checks that it left none behind. From outside, as
// the engine's zygotes only end with the process that started them.
int Supervise(pid_t child) {
  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  if (WIFSIGNALED(status)) std::printf("FAIL killed by signal %d\n", WTERMSIG(status));
  const auto deadline = Clock::now() + std::chrono::seconds(5);
  std::vector<Process> left;
  for (;;) {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
    left = Descendants();
    if (left.empty() || Clock::now() >= deadline) break;
    usleep(50 * 1000);
  }
  if (left.empty()) {
    std::printf("ok   8 no process left\n");
  } else {
    std::printf("FAIL 8 processes still there 5 s after the end: %s\n", Describe(left).c_str());
    ok = false;
  }
  std::printf(ok ? "cef_smoke: all ok\n" : "cef_smoke: FAILED\n");
  return ok ? 0 : 1;
}

bool IsEngineChild(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], "--type=", 7) == 0) return true;
  }
  return false;
}

}  // namespace
}  // namespace sill

int main(int argc, char** argv) {
  if (!sill::IsEngineChild(argc, argv)) {
    setvbuf(stdout, nullptr, _IONBF, 0);  // a crash must not take the lines before it
    // Processes whose parent ends come to this one, so the check at the end sees them.
    if (prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
      std::printf("note: PR_SET_CHILD_SUBREAPER failed: %s\n", std::strerror(errno));
    }
    const pid_t child = fork();
    if (child < 0) {
      std::printf("FAIL setup: fork: %s\n", std::strerror(errno));
      return 1;
    }
    if (child > 0) return sill::Supervise(child);
    prctl(PR_SET_PDEATHSIG, SIGKILL);  // nothing stays if the caller gives up on the supervisor
  }
  const int code = sill::RunEngineProcess(argc, argv);
  if (code >= 0) return code;
  sill::EngineStyle style = sill::EngineStyle::kChrome;
  bool log = false;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument == "--style=chrome") {
      style = sill::EngineStyle::kChrome;
    } else if (argument == "--style=alloy") {
      style = sill::EngineStyle::kAlloy;
    } else if (argument == "--log") {
      log = true;
    } else {
      std::printf("usage: cef_smoke [--style=chrome|alloy] [--log], not \"%s\"\n", argv[i]);
      return 2;
    }
  }
  sill::Smoke smoke(style, log);
  return smoke.Run();
}
