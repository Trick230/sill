// A notification that a page asks to show. Shared by whoever shows it.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace sill {

class PageNotice {
 public:
  struct Impl;
  explicit PageNotice(std::unique_ptr<Impl> impl);
  PageNotice(const PageNotice&) = delete;
  PageNotice& operator=(const PageNotice&) = delete;
  ~PageNotice();

  std::wstring Title() const;
  std::wstring Body() const;
  bool Stays() const;  // it asks to stay until the user answers

  void Shown();
  void Clicked();
  void Closed();
  // The page takes it back. Called inside the engine's own event, not on a later turn.
  void OnCloseRequested(std::function<void()> requested);

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace sill
