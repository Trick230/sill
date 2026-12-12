// One live page: a CEF browser in a window of ours.
#pragma once

#include <memory>
#include <string>

#include "core/geometry.h"
#include "core/tab_model.h"
#include "engine/cef/engine_events.h"
#include "engine/engine_controller.h"
#include "engine/tab_view_delegate.h"

namespace sill {

class TabView final : private EngineEvents {
 public:
  TabView(TabId id, std::unique_ptr<EngineController> controller, TabViewDelegate* delegate);
  // Closes the page.
  ~TabView();
  TabView(const TabView&) = delete;
  TabView& operator=(const TabView&) = delete;

  // False when the controller came without a usable page.
  bool valid() const;

  void Navigate(const std::wstring& url);
  void Reload();
  void GoBack();
  void GoForward();
  bool CanGoBack() const;
  bool CanGoForward() const;
  std::wstring Source() const;

  void Show(const Rect& bounds);
  void Hide();
  void SetBounds(const Rect& bounds);
  void Focus();

  bool visible() const { return visible_; }

 private:
  void OnNavigating() override;
  void OnTitle(const std::wstring& title) override;
  void OnAddress(const std::wstring& url) override;
  void OnLoadingState(bool loading, bool can_go_back, bool can_go_forward) override;
  void OnLoadStart(const std::wstring& url, const std::wstring& title) override;
  void OnLoadEnd(int http_status) override;
  void OnLoadError(int code, const std::wstring& failed_url) override;
  void OnStatus(const std::wstring& text) override;
  void OnFocus() override;

  TabId id_;
  std::unique_ptr<EngineController> controller_;
  TabViewDelegate* delegate_;
  bool visible_ = false;
  void TellUrl(const std::wstring& url);
  void TellLoading();
  void TellLoaded(bool ok);

  bool navigated_ = false;  // nothing is told before the first Navigate
  bool told_ = false;       // OnViewLoading was called and OnViewLoaded was not
  bool content_ = false;    // the document of the load that was told is there
  std::wstring url_;        // the last one told
  bool can_go_back_ = false;
  bool can_go_forward_ = false;
};

}  // namespace sill
