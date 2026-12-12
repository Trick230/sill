// The single CEF browser process group. Started by the first page, not by the window.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/geometry.h"
#include "engine/engine_controller.h"
#include "engine/environment.h"
#include "platform/native_window.h"
#include "platform/ui_thread.h"

namespace sill {

// First thing in main. Runs a child process of the engine to its end and returns its exit code;
// -1 in the browser's own process, which goes on.
int RunEngineProcess(int argc, char** argv);

// How the engine's pages are made. Chrome style is the default; Alloy has fewer parts of its own.
enum class EngineStyle { kChrome, kAlloy };

class Environment {
 public:
  struct Config {
    UiThread* ui = nullptr;
    std::wstring user_data_dir;
    // Added to the command line of the engine, as "name" or "name=value": for tests. What the user
    // types on the command line never reaches it.
    std::vector<std::string> switches;
    bool log = false;  // the engine's own log, to stderr
    EngineStyle style = EngineStyle::kChrome;
  };

  explicit Environment(Config config);
  ~Environment();
  Environment(const Environment&) = delete;
  Environment& operator=(const Environment&) = delete;

  // Starts the engine on first use. Calls `ready` once it can make pages, with false if it could
  // not start, which is remembered.
  void Get(std::function<void(bool)> ready);

  // A view in a window, at `bounds` in it. `made` gets null when the engine is missing or the view
  // could not be made. Neither is called if `wanted` is set and says no by the time the engine is
  // ready, or when the view exists (the view is closed then).
  void MakeView(NativeWindow parent, Rect bounds,
                std::function<void(std::unique_ptr<EngineController>)> made,
                std::function<bool()> wanted = {});

  // No new views from now on. `stopped` is called, never from inside the engine, once every browser
  // was closed. Views that others still own are closed by force. The parent windows must stay until
  // then: if X destroys the window of a browser with its parent, the browser never ends.
  void Stop(std::function<void()> stopped);

  // Ends the engine. After UiThread::Run() returned, and with no reference to the engine left.
  void Shutdown();

 private:
  enum class State { kIdle, kStarting, kReady, kFailed, kClosed };
  struct Pending {
    std::unique_ptr<EngineController> controller;
    std::function<void(std::unique_ptr<EngineController>)> made;
    std::function<bool()> wanted;
  };

  void Start();
  void Ready(bool ok);
  void Create(NativeWindow parent, Rect bounds,
              std::function<void(std::unique_ptr<EngineController>)> made,
              std::function<bool()> wanted);
  void OnCreated(EngineController* controller);
  void OnClosed();
  void FinishStop();

  Config config_;
  State state_ = State::kIdle;
  bool initialized_ = false;
  bool stopping_ = false;
  int open_ = 0;  // browsers asked for that were not closed yet
  std::vector<std::function<void(bool)>> waiting_;
  std::vector<Pending> pending_;
  std::vector<EngineController*> live_;
  std::vector<std::function<void()>> stopped_;
  // Expires with this object, so what the engine calls late finds it gone.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
