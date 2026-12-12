// A TabViewDelegate that does nothing, for checks that care about a few calls.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "engine/tab_view_delegate.h"

namespace sill {

class QuietDelegate : public TabViewDelegate {
 public:
  void OnViewTitle(TabId, std::wstring) override {}
  void OnViewUrl(TabId, std::wstring) override {}
  bool OnViewNavigating(TabId, const std::wstring&) override { return false; }
  std::wstring OnViewScript(const std::wstring&) override { return {}; }
  void OnViewLoading(TabId) override {}
  void OnViewContent(TabId, std::wstring, bool) override {}
  void OnViewLoaded(TabId, bool) override {}
  void OnViewMoved(TabId) override {}
  void OnViewDownload(TabId, DownloadStart&) override {}
  void OnViewSound(TabId, bool) override {}
  void OnViewHistory(TabId) override {}
  void OnViewIcon(TabId, const std::string&) override {}
  void OnViewNewWindow(TabId, NewWindowRequest&) override {}
  void OnViewCloseRequested(TabId) override {}
  void OnViewProcessGone(TabId, bool) override {}
  void OnViewFullscreen(TabId, bool) override {}
  void OnViewMenu(TabId, std::vector<MenuItem>, Point,
                  std::function<void(std::optional<int>)>) override {}
  void OnViewInspect(TabId, Point) override {}
  void OnViewFound(TabId, int, int) override {}
  void OnViewAsk(TabId, Question, QuestionDone) override {}
  void OnViewPermission(TabId) override {}
  void OnViewOutside(const std::wstring&) override {}
  void OnViewProblem(TabId, std::optional<PageProblem>) override {}
  bool OnViewCertificate(TabId, const std::wstring&, const std::wstring&) override { return false; }
  void OnViewPick(TabId, long long, PickRequest) override {}
  void OnViewPickClosed(TabId) override {}
  void OnViewHere(TabId, long long, const std::wstring&) override {}
  void OnViewEntered(TabId, const std::wstring&, const std::wstring&,
                     const std::wstring&) override {}
  void OnViewHeldKey(TabId, const std::wstring&) override {}
  void OnViewStatus(TabId, std::wstring) override {}
  void OnViewZoom(TabId, double) override {}
  void OnViewNotice(TabId, std::shared_ptr<PageNotice>, std::wstring) override {}
  bool OnViewKey(uint32_t, bool) override { return false; }
  void OnViewFocused() override {}
};

}  // namespace sill
