// The CEF browser of a view, from the first request until the page takes it over. Destroying it
// closes the browser by force. Holds no CEF type here: client.h reaches the inside.
#pragma once

#include <functional>
#include <memory>

#include "engine/cef/engine_events.h"
#include "engine/engine_controller.h"

namespace sill {

class EngineController {
 public:
  struct Hooks {
    std::function<void(EngineController*)> created;    // after OnAfterCreated
    std::function<void()> closed;                      // after OnBeforeClose
    std::function<void(EngineController*)> destroyed;  // from the destructor
  };

  explicit EngineController(Hooks hooks);
  EngineController(const EngineController&) = delete;
  EngineController& operator=(const EngineController&) = delete;
  ~EngineController();

  // True once the browser exists, until it is gone.
  bool has_browser() const;
  void SetEvents(EngineEvents* events) { events_ = events; }
  EngineEvents* events() const { return events_; }
  void Created();

  // For client.h.
  struct Impl;
  Impl& impl() const { return *impl_; }

  // Closes the browser without asking the page. Safe to call again.
  void Close();

 private:
  Hooks hooks_;
  std::unique_ptr<Impl> impl_;
  EngineEvents* events_ = nullptr;
};

}  // namespace sill
