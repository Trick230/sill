// What a live page tells the host that owns it.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/geometry.h"
#include "core/menu_item.h"
#include "core/page_problem.h"
#include "core/pick.h"
#include "core/question.h"
#include "core/tab_model.h"
#include "engine/download_start.h"
#include "engine/new_window_request.h"
#include "engine/page_notice.h"

namespace sill {

// Called on the UI thread, possibly from inside an engine callback: implementations must not
// destroy the view before returning.
class TabViewDelegate {
 public:
  virtual void OnViewTitle(TabId id, std::wstring title) = 0;
  virtual void OnViewUrl(TabId id, std::wstring url) = 0;
  // True when another address is loaded instead.
  virtual bool OnViewNavigating(TabId id, const std::wstring& url) = 0;
  // A script to run in the page before its own, or empty.
  virtual std::wstring OnViewScript(const std::wstring& url) = 0;
  virtual void OnViewLoading(TabId id) = 0;
  // The new document exists, or what stands in its place.
  virtual void OnViewContent(TabId id, std::wstring url, bool error) = 0;
  virtual void OnViewLoaded(TabId id, bool ok) = 0;
  virtual void OnViewMoved(TabId id) = 0;  // to another address of the same document
  virtual void OnViewDownload(TabId id, DownloadStart& start) = 0;
  virtual void OnViewSound(TabId id, bool playing) = 0;
  virtual void OnViewHistory(TabId id) = 0;  // back or forward became possible or not
  virtual void OnViewIcon(TabId id, const std::string& png) = 0;
  virtual void OnViewNewWindow(TabId opener, NewWindowRequest& request) = 0;
  virtual void OnViewCloseRequested(TabId id) = 0;
  virtual void OnViewProcessGone(TabId id, bool whole_browser) = 0;
  virtual void OnViewFullscreen(TabId id, bool on) = 0;
  // The page wants a menu, at a point of its own window. `done` has to be called, with the row that
  // was chosen or with nothing.
  virtual void OnViewMenu(TabId id, std::vector<MenuItem> items, Point point,
                          std::function<void(std::optional<int>)> done) = 0;
  virtual void OnViewInspect(TabId id, Point point) = 0;         // in pixels of the page
  virtual void OnViewFound(TabId id, int index, int count) = 0;  // the index is from 1
  // Has to be answered, or taken back.
  virtual void OnViewAsk(TabId id, Question question, QuestionDone done) = 0;
  virtual void OnViewPermission(TabId id) = 0;              // was given or refused
  virtual void OnViewOutside(const std::wstring& uri) = 0;  // the user lets it open elsewhere
  virtual void OnViewProblem(TabId id, std::optional<PageProblem> problem) = 0;
  // True when the user took the risk of this certificate, for this host.
  virtual bool OnViewCertificate(TabId id, const std::wstring& host, const std::wstring& pem) = 0;
  virtual void OnViewPick(TabId id, long long context, PickRequest request) = 0;
  virtual void OnViewPickClosed(TabId id) = 0;
  // A document of this origin can be told to leave sign-ins to Sill.
  virtual void OnViewHere(TabId id, long long context, const std::wstring& origin) = 0;
  virtual void OnViewEntered(TabId id, const std::wstring& origin, const std::wstring& user,
                             const std::wstring& password) = 0;
  virtual void OnViewHeldKey(TabId id, const std::wstring& key) = 0;
  virtual void OnViewStatus(TabId id, std::wstring text) = 0;  // the link under the pointer
  virtual void OnViewZoom(TabId id, double factor) = 0;        // by the user
  virtual void OnViewNotice(TabId id, std::shared_ptr<PageNotice> notice, std::wstring origin) = 0;
  // True when the key is a Sill shortcut and the page must not see it.
  virtual bool OnViewKey(uint32_t virtual_key, bool repeated) = 0;
  virtual void OnViewFocused() = 0;  // the page took the keyboard, as a click on it does

 protected:
  ~TabViewDelegate() = default;
};

struct ProbeResult {
  bool safe = false;  // nothing typed and not sent
  double scroll_y = 0;
};

}  // namespace sill
