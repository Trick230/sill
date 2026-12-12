#include "engine/cef/environment.h"

#include <algorithm>
#include <string>
#include <utility>

#include "core/path.h"
#include "engine/cef/client.h"
#include "engine/cef/engine_controller.h"
#include "engine/cef/strings.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_version.h"

namespace sill {
namespace {

int starting = 0;  // what the engine was asked to make and did not answer about yet

int saved_argc = 0;
char** saved_argv = nullptr;

// The browser process hands its arguments to CefInitialize, after RunEngineProcess saw them.
CefMainArgs MainArgs() {
  static char program[] = "sill";
  static char* fallback[] = {program, nullptr};
  return saved_argv ? CefMainArgs(saved_argc, saved_argv) : CefMainArgs(1, fallback);
}

class Handler final : public CefBrowserProcessHandler {
 public:
  explicit Handler(std::function<void()> initialized) : initialized_(std::move(initialized)) {}

  void OnContextInitialized() override { initialized_(); }

  // Nothing is opened by Chromium itself: a second start of the app finds this one.
  bool OnAlreadyRunningAppRelaunch(CefRefPtr<CefCommandLine>, const CefString&) override {
    return true;
  }

 private:
  std::function<void()> initialized_;

  IMPLEMENT_REFCOUNTING(Handler);
};

// Holds the command line of the browser process and a token of the Environment, never the
// Environment: CEF keeps it for as long as it likes.
class App final : public CefApp {
 public:
  App(std::vector<std::string> switches, bool log, std::function<void()> initialized)
      : switches_(std::move(switches)), log_(log), handler_(new Handler(std::move(initialized))) {}

  void OnBeforeCommandLineProcessing(const CefString& process_type,
                                     CefRefPtr<CefCommandLine> command_line) override {
    if (!process_type.empty()) return;
    // The parent window is an X11 one.
    command_line->AppendSwitchWithValue("ozone-platform", "x11");
    if (log_) command_line->AppendSwitchWithValue("enable-logging", "stderr");
    for (const std::string& text : switches_) {
      const size_t equals = text.find('=');
      if (equals == std::string::npos) {
        command_line->AppendSwitch(text);
      } else {
        command_line->AppendSwitchWithValue(text.substr(0, equals), text.substr(equals + 1));
      }
    }
  }

  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return handler_; }

 private:
  std::vector<std::string> switches_;
  bool log_;
  CefRefPtr<Handler> handler_;

  IMPLEMENT_REFCOUNTING(App);
};

}  // namespace

int RunEngineProcess(int argc, char** argv) {
  saved_argc = argc;
  saved_argv = argv;
  return CefExecuteProcess(CefMainArgs(argc, argv), nullptr, nullptr);
}

bool IsEngineStarting() { return starting > 0; }

std::wstring EngineVersion() {
  return std::to_wstring(CHROME_VERSION_MAJOR) + L"." + std::to_wstring(CHROME_VERSION_MINOR) +
         L"." + std::to_wstring(CHROME_VERSION_BUILD) + L"." +
         std::to_wstring(CHROME_VERSION_PATCH);
}

Environment::Environment(Config config) : config_(std::move(config)) {}

Environment::~Environment() {
  alive_.reset();
  Shutdown();
}

void Environment::Get(std::function<void(bool)> ready) {
  if (stopping_ || state_ == State::kFailed || state_ == State::kClosed) {
    ready(false);
    return;
  }
  if (state_ == State::kReady) {
    ready(true);
    return;
  }
  waiting_.push_back(std::move(ready));
  if (state_ == State::kIdle) Start();
}

void Environment::Start() {
  state_ = State::kStarting;
  ++starting;
  const std::weak_ptr<int> alive = alive_;
  CefSettings settings;
  settings.no_sandbox = 0;
  settings.multi_threaded_message_loop = 0;
  settings.external_message_pump = 0;
  // The command line of the user never reaches Chromium: App adds the switches that are ours.
  settings.command_line_args_disabled = 1;
  // Else SIGTERM and SIGINT end only the engine's loop, and UiThread::Run() goes on for ever.
  settings.disable_signal_handlers = 1;
  settings.log_severity = config_.log ? LOGSEVERITY_INFO : LOGSEVERITY_DISABLE;
  settings.background_color = 0xFFFFFFFFu;
  // The cache is the root or a direct child of it.
  const std::wstring root = JoinPath(config_.user_data_dir, L"engine");
  CefString(&settings.root_cache_path) = ToCef(root);
  CefString(&settings.cache_path) = ToCef(JoinPath(root, L"Default"));
  UiThread* const ui = config_.ui;
  const CefRefPtr<App> app(new App(config_.switches, config_.log, [this, alive, ui] {
    if (alive.expired()) return;
    // Not inside the engine's own call.
    ui->Post([this, alive] {
      if (!alive.expired()) Ready(true);
    });
  }));
  if (!CefInitialize(MainArgs(), settings, app, nullptr)) {
    ui->Post([this, alive] {
      if (!alive.expired()) Ready(false);
    });
    return;
  }
  initialized_ = true;
  // The engine's loop waits from the next turn on, over the same glib context as ours.
  ui->RunWith(CefRunMessageLoop, CefQuitMessageLoop);
}

void Environment::Ready(bool ok) {
  if (state_ != State::kStarting) return;
  --starting;
  state_ = ok ? State::kReady : State::kFailed;
  const std::vector<std::function<void(bool)>> waiting = std::exchange(waiting_, {});
  // A view asked for before Stop is not made.
  const std::weak_ptr<int> alive = alive_;
  for (const std::function<void(bool)>& ready : waiting) {
    ready(ok && !stopping_);
    if (alive.expired()) return;
  }
  FinishStop();
}

void Environment::MakeView(NativeWindow parent, Rect bounds,
                           std::function<void(std::unique_ptr<EngineController>)> made,
                           std::function<bool()> wanted) {
  Get([this, alive = std::weak_ptr<int>(alive_), parent, bounds, made = std::move(made),
       wanted = std::move(wanted)](bool ok) mutable {
    if (alive.expired() || (wanted && !wanted())) return;
    if (!ok) {
      made(nullptr);
      return;
    }
    Create(parent, bounds, std::move(made), std::move(wanted));
  });
}

void Environment::Create(NativeWindow parent, Rect bounds,
                         std::function<void(std::unique_ptr<EngineController>)> made,
                         std::function<bool()> wanted) {
  const std::weak_ptr<int> alive = alive_;
  EngineController::Hooks hooks;
  hooks.created = [this, alive](EngineController* controller) {
    if (alive.expired()) return;
    // Not inside the engine's own call.
    config_.ui->Post([this, alive, controller] {
      if (!alive.expired()) OnCreated(controller);
    });
  };
  hooks.closed = [this, alive] {
    if (!alive.expired()) OnClosed();
  };
  hooks.destroyed = [this, alive](EngineController* controller) {
    if (alive.expired()) return;
    live_.erase(std::remove(live_.begin(), live_.end(), controller), live_.end());
  };
  auto controller = std::make_unique<EngineController>(std::move(hooks));
  CefWindowInfo info;
  info.SetAsChild(parent, CefRect(bounds.left, bounds.top, std::max(bounds.width(), 1),
                                  std::max(bounds.height(), 1)));
  info.runtime_style =
      config_.style == EngineStyle::kAlloy ? CEF_RUNTIME_STYLE_ALLOY : CEF_RUNTIME_STYLE_CHROME;
  CefBrowserSettings settings;
  // No address: about:blank would stay in the history, behind the first page.
  // Synchronous: a failure is known here, so the counts below are right. OnAfterCreated may come
  // before it returns; what it asks for is posted.
  if (!CefBrowserHost::CreateBrowserSync(info, ClientOf(*controller), CefString(), settings,
                                         nullptr, nullptr)) {
    made(nullptr);
    return;
  }
  ++open_;
  ++starting;
  live_.push_back(controller.get());
  pending_.push_back({std::move(controller), std::move(made), std::move(wanted)});
}

void Environment::OnCreated(EngineController* controller) {
  const auto it = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& pending) {
    return pending.controller.get() == controller;
  });
  if (it == pending_.end()) return;
  Pending pending = std::move(*it);
  pending_.erase(it);
  --starting;
  // Whoever asked has gone, or the engine stops: the controller closes the browser as it goes.
  if (pending.wanted && !pending.wanted()) return;
  if (stopping_) {
    pending.made(nullptr);
    return;
  }
  pending.made(std::move(pending.controller));
}

void Environment::OnClosed() {
  --open_;
  if (open_ > 0 || stopped_.empty() || state_ == State::kStarting) return;
  // Called from inside the engine: the work is posted.
  config_.ui->Post([this, alive = std::weak_ptr<int>(alive_)] {
    if (!alive.expired()) FinishStop();
  });
}

void Environment::FinishStop() {
  if (open_ > 0 || stopped_.empty() || state_ == State::kStarting) return;
  const std::vector<std::function<void()>> done = std::exchange(stopped_, {});
  for (const std::function<void()>& stopped : done) stopped();
}

void Environment::Stop(std::function<void()> stopped) {
  stopping_ = true;
  config_.ui->Post(
      [this, alive = std::weak_ptr<int>(alive_), stopped = std::move(stopped)]() mutable {
        if (alive.expired()) return;
        stopped_.push_back(std::move(stopped));
        const std::vector<EngineController*> live = live_;
        for (EngineController* controller : live) controller->Close();
        FinishStop();
      });
}

void Environment::Shutdown() {
  if (state_ == State::kStarting) --starting;
  state_ = State::kClosed;
  starting -= static_cast<int>(pending_.size());
  // What was asked for and not handed over holds references to the engine.
  pending_.clear();
  if (!initialized_) return;
  initialized_ = false;
  CefShutdown();
}

}  // namespace sill
