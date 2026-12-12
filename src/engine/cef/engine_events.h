// What the browser of a view tells, for its main frame only.
#pragma once

#include <string>

namespace sill {

// Called on the UI thread, possibly from inside an engine callback. Set on the controller by the
// one that owns it now, and taken off before that one goes.
class EngineEvents {
 public:
  // A navigation of the main frame is about to start; not a redirect of one.
  virtual void OnNavigating() = 0;
  virtual void OnTitle(const std::wstring& title) = 0;
  virtual void OnAddress(const std::wstring& url) = 0;
  // Of the whole browser: any frame, going back or forward becoming possible.
  virtual void OnLoadingState(bool loading, bool can_go_back, bool can_go_forward) = 0;
  // The document is there. `title` is what the history has for it, empty for a new one.
  virtual void OnLoadStart(const std::wstring& url, const std::wstring& title) = 0;
  // 0 when there was no HTTP answer, as for a file or a page kept whole for going back.
  virtual void OnLoadEnd(int http_status) = 0;
  virtual void OnLoadError(int code, const std::wstring& failed_url) = 0;
  virtual void OnStatus(const std::wstring& text) = 0;
  virtual void OnFocus() = 0;

 protected:
  ~EngineEvents() = default;
};

}  // namespace sill
