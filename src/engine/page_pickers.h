// Notices when a list, a calendar or a colour of a page is opened, so that Sill shows it instead of
// the engine. The script that does is in a world of its own: the page does not see it.
#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>

#include "core/pick.h"
#include "engine/com.h"

namespace sill {

class PagePickers {
 public:
  struct Callbacks {
    // `context` is for Answer.
    std::function<void(long long context, PickRequest request)> on_open;
    std::function<void()> on_close;  // the page moved, or went
    // A sign-in that the user sent. Either of them may be empty.
    std::function<void(const std::wstring& origin, const std::wstring& user,
                       const std::wstring& password)>
        on_entered;
    std::function<void(const std::wstring& key)> on_key;  // while KeepKeys; named as pages do
  };

  PagePickers(ComPtr<ICoreWebView2> view, Callbacks callbacks);
  ~PagePickers();
  PagePickers(const PagePickers&) = delete;
  PagePickers& operator=(const PagePickers&) = delete;

  // Also after something else used the protocol, as the developer tools do.
  void Install();
  void Choose(long long context, int turn, int index);  // of a list
  // Nothing more is told while the user is still at it.
  void Put(long long context, int turn, const std::wstring& value, bool last);
  void Closed(long long context, int turn);
  // Only while the page is of that origin, which it cannot pretend.
  void Fill(long long context, int turn, const std::wstring& origin, const std::wstring& user,
            const std::wstring& password);
  // The page does not see the keys, and they are told.
  void KeepKeys(bool keep);

 private:
  void Enter(const std::wstring& frame);
  void Listen(long long context, const std::wstring& expression);
  void OnMessage(long long context, const std::wstring& lines);
  void Run(long long context, const std::wstring& call);
  void Evaluate(long long context, const std::wstring& expression);

  ComPtr<ICoreWebView2> view_;
  Callbacks callbacks_;
  ComPtr<ICoreWebView2DevToolsProtocolEventReceiver> receiver_;
  EventRegistrationToken token_{};
  std::set<long long> contexts_;
  long long open_ = -1;  // where the last one was opened
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
