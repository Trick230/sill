// Notices when a list, a calendar or a colour of a page is opened, so that Sill shows it instead of
// the engine. The script that does is in a world of its own: the page does not see it.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/pick.h"
#include "engine/webview2/com.h"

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
    // A document of this origin is there: Quiet when Sill keeps passwords for it.
    std::function<void(long long context, const std::wstring& origin)> on_here;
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
  // `values` is of ToScript. The same is asked of the page.
  void FillForm(long long context, int turn, const std::wstring& origin,
                const std::wstring& values);
  // The page does not see the keys, and they are told.
  void KeepKeys(bool keep);
  // The field of the user in a sign-in asks the engine for no suggestions of its own.
  void Quiet(long long context);

 private:
  // A world of the script, in a session: "" for the page, or that of a frame of another site.
  struct Context {
    std::wstring session;
    long long id = 0;
  };
  struct Frame {          // of another site, by its session
    std::wstring parent;  // the session of the document that holds it
    std::wstring frame;   // its id
  };
  using Receiver = ComPtr<ICoreWebView2DevToolsProtocolEventReceiver>;
  using Handler = std::function<void(const std::wstring& session, const std::wstring& json)>;
  using Done = std::function<void(bool ok, const std::wstring& json)>;

  void Subscribe(const wchar_t* event, Handler handler);
  void Call(const std::wstring& session, const wchar_t* method, const std::wstring& params,
            Done done);
  void Attach(const std::wstring& session);  // follows its frames, and those of other sites in it
  void Enter(const std::wstring& session, const std::wstring& frame);
  void Listen(long long key, const std::wstring& expression);
  void OnMessage(long long key, const std::wstring& lines);
  // Where a frame of another site starts in the window, in its pixels.
  void Place(const std::wstring& session, double ratio,
             std::function<void(bool ok, int x, int y)> done);
  void Run(long long key, const std::wstring& call);
  void Evaluate(long long key, const std::wstring& expression);

  ComPtr<ICoreWebView2> view_;
  Callbacks callbacks_;
  std::vector<std::pair<Receiver, EventRegistrationToken>> receivers_;
  std::map<long long, Context> contexts_;  // by a key of Sill's own: ids are only of a session
  std::map<std::wstring, Frame> frames_;
  long long next_ = 0;
  long long open_ = -1;  // where the last one was opened
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
