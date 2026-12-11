// A window that a page asks for, as the engine tells it.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace sill {

class TabView;

// A window that a page asked for and waits for. The page is told in every case: also when this is
// let go before it was given a view.
class PendingWindow {
 public:
  struct Impl;
  explicit PendingWindow(std::unique_ptr<Impl> impl);
  PendingWindow(const PendingWindow&) = delete;
  PendingWindow& operator=(const PendingWindow&) = delete;
  ~PendingWindow();  // later, by the poster it was given: this may be inside the engine's own call

  // The page gets this view as its window and goes on.
  void Give(TabView& view);

 private:
  std::unique_ptr<Impl> impl_;
};

class NewWindowRequest {
 public:
  struct Impl;
  explicit NewWindowRequest(std::unique_ptr<Impl> impl);
  NewWindowRequest(const NewWindowRequest&) = delete;
  NewWindowRequest& operator=(const NewWindowRequest&) = delete;
  ~NewWindowRequest();

  bool user_initiated() const;
  std::wstring url() const;
  bool has_size() const;  // a popup with a size of its own
  void Refuse();          // no window, and the page goes on

  // Holds the page back until the window is given. Null when it cannot.
  std::shared_ptr<PendingWindow> Defer(std::function<void(std::function<void()>)> post);

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace sill
