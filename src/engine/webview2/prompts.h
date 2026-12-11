// What a page asks of the user, put into questions that Sill shows instead of the engine.
#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>

#include "core/question.h"
#include "engine/permissions.h"
#include "engine/webview2/com.h"

namespace sill {

class Prompts {
 public:
  struct Callbacks {
    std::function<void(Question, QuestionDone)> ask;
    std::function<void(PermissionKind kind, bool allowed)> permission_given;
    std::function<void(const std::wstring& uri)> open_outside;  // in the program for it
  };

  Prompts(ComPtr<ICoreWebView2> view, Callbacks callbacks);
  Prompts(const Prompts&) = delete;
  Prompts& operator=(const Prompts&) = delete;

  void OnNewDocument();

 private:
  void SubscribeDialogs();
  void SubscribePermissions();
  void SubscribeSignIn();
  void SubscribeOutside();
  void SubscribeClientCertificates();
  void OnDialog(ICoreWebView2ScriptDialogOpeningEventArgs* args);
  void OnPermission(ICoreWebView2PermissionRequestedEventArgs* args);
  void OnSignIn(ICoreWebView2BasicAuthenticationRequestedEventArgs* args);
  void OnOutside(ICoreWebView2LaunchingExternalUriSchemeEventArgs* args);
  void OnClientCertificate(ICoreWebView2ClientCertificateRequestedEventArgs* args);

  ComPtr<ICoreWebView2> view_;
  Callbacks callbacks_;
  // Of the document: how many dialogs it showed, whether it may show more, and what the user did
  // not want to answer.
  uint32_t document_ = 0;
  int dialogs_ = 0;
  bool silenced_ = false;
  bool outside_refused_ = false;
  std::set<PermissionKind> refused_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace sill
