#include "engine/webview2/prompts.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "core/url_input.h"
#include "engine/webview2/permissions.h"
#include "platform/shell.h"

namespace sill {
namespace {

constexpr size_t kMaxText = 2'000;
constexpr size_t kMaxInput = 4'000;
constexpr size_t kMaxOutsideUri = 2'048;

std::wstring Shortened(std::wstring text, size_t length) {
  if (text.size() > length) {
    text.resize(length);
    text += L"\u2026";
  }
  return text;
}

// The site, or a name for what has none.
std::wstring Who(const std::wstring& uri) {
  return Host(uri).empty() ? std::wstring(L"This page") : DisplayHost(uri);
}

// What was written does not stay in memory.
void WipeFields(Answer& answer) {
  for (std::wstring& field : answer.fields) {
    SecureZeroMemory(field.data(), field.size() * sizeof(wchar_t));
  }
}

std::wstring SchemeOf(std::wstring_view uri) { return std::wstring(uri.substr(0, uri.find(L':'))); }

}  // namespace

Prompts::Prompts(ComPtr<ICoreWebView2> view, Callbacks callbacks)
    : view_(std::move(view)), callbacks_(std::move(callbacks)) {
  SubscribeDialogs();
  SubscribePermissions();
  SubscribeSignIn();
  SubscribeOutside();
  SubscribeClientCertificates();
}

void Prompts::OnNewDocument() {
  ++document_;
  dialogs_ = 0;
  silenced_ = false;
  outside_refused_ = false;
  refused_.clear();
}

void Prompts::SubscribeDialogs() {
  EventRegistrationToken token;
  const HRESULT result = view_->add_ScriptDialogOpening(
      SILL_CALLBACK(ScriptDialogOpeningEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs* args) {
                      OnDialog(args);
                    })
          .get(),
      &token);
  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(result) && SUCCEEDED(view_->get_Settings(settings.Out()))) {
    settings->put_AreDefaultScriptDialogsEnabled(FALSE);
  }
}

void Prompts::OnDialog(ICoreWebView2ScriptDialogOpeningEventArgs* args) {
  COREWEBVIEW2_SCRIPT_DIALOG_KIND kind{};
  CoString uri;
  CoString message;
  CoString text;
  args->get_Kind(&kind);
  args->get_Uri(uri.Out());
  args->get_Message(message.Out());
  args->get_DefaultText(text.Out());
  const bool leaving = kind == COREWEBVIEW2_SCRIPT_DIALOG_KIND_BEFOREUNLOAD;
  const bool prompt = kind == COREWEBVIEW2_SCRIPT_DIALOG_KIND_PROMPT;
  if (silenced_ && !leaving) return;  // as if it had been taken back
  ComPtr<ICoreWebView2Deferral> deferral;
  if (FAILED(args->GetDeferral(deferral.Out()))) return;
  Question question;
  if (leaving) {
    question.title = L"Leave this page?";
    question.text = L"What you changed on it may not be saved.";
    question.buttons = {L"Leave", L"Stay"};
    question.leaving = true;
  } else {
    question.title = Who(uri.c_str()) + L" says";
    question.text = Shortened(message.c_str(), kMaxText);
    question.buttons = {L"OK"};
    if (kind != COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT) question.buttons.push_back(L"Cancel");
    if (prompt) {
      question.fields.push_back({.label = {}, .text = Shortened(text.c_str(), kMaxInput)});
    }
    if (++dialogs_ > 1) question.check = L"Do not let this page show more of these";
  }
  callbacks_.ask(std::move(question),
                 [this, alive = std::weak_ptr<int>(alive_), document = document_, deferral, prompt,
                  kept = ComPtr<ICoreWebView2ScriptDialogOpeningEventArgs>::Share(args)](
                     const std::optional<Answer>& answer) {
                   if (answer && answer->button == 0) {
                     if (prompt && !answer->fields.empty())
                       kept->put_ResultText(answer->fields[0].c_str());
                     kept->Accept();
                   }
                   if (answer && answer->checked && !alive.expired() && document == document_) {
                     silenced_ = true;
                   }
                   deferral->Complete();
                 });
}

void Prompts::SubscribePermissions() {
  EventRegistrationToken token;
  view_->add_PermissionRequested(
      SILL_CALLBACK(PermissionRequestedEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) {
                      OnPermission(args);
                    })
          .get(),
      &token);
}

void Prompts::OnPermission(ICoreWebView2PermissionRequestedEventArgs* args) {
  COREWEBVIEW2_PERMISSION_KIND engine_kind{};
  CoString uri;
  args->get_PermissionKind(&engine_kind);
  const PermissionKind kind = ToPermissionKind(engine_kind);
  args->get_Uri(uri.Out());
  const wchar_t* wish = PermissionWish(kind);
  if (!wish) return;
  const auto shared = ComPtr<ICoreWebView2PermissionRequestedEventArgs>::Share(args);
  const auto saves = SILL_AS(shared, ICoreWebView2PermissionRequestedEventArgs3);
  ComPtr<ICoreWebView2Deferral> deferral;
  if (refused_.contains(kind)) {
    args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
    if (saves) saves->put_SavesInProfile(FALSE);
    return;
  }
  if (FAILED(args->GetDeferral(deferral.Out()))) return;
  Question question;
  question.title = Who(uri.c_str());
  question.text = std::wstring(L"Wants to ") + wish + L".";
  question.buttons = {L"Allow", L"Block"};
  question.urgent = false;
  callbacks_.ask(std::move(question),
                 [this, alive = std::weak_ptr<int>(alive_), document = document_, shared, saves,
                  deferral, kind](const std::optional<Answer>& answer) {
                   const bool allowed = answer && answer->button == 0;
                   shared->put_State(allowed ? COREWEBVIEW2_PERMISSION_STATE_ALLOW
                                             : COREWEBVIEW2_PERMISSION_STATE_DENY);
                   // What was not answered is asked again another time.
                   if (saves) saves->put_SavesInProfile(answer ? TRUE : FALSE);
                   deferral->Complete();
                   if (alive.expired()) return;
                   if (!answer && document == document_) refused_.insert(kind);
                   callbacks_.permission_given(kind, allowed);
                 });
}

void Prompts::SubscribeSignIn() {
  const auto view10 = SILL_AS(view_, ICoreWebView2_10);
  if (!view10) return;
  EventRegistrationToken token;
  view10->add_BasicAuthenticationRequested(
      SILL_CALLBACK(
          BasicAuthenticationRequestedEventHandler,
          [this](ICoreWebView2*, ICoreWebView2BasicAuthenticationRequestedEventArgs* args) {
            OnSignIn(args);
          })
          .get(),
      &token);
}

void Prompts::OnSignIn(ICoreWebView2BasicAuthenticationRequestedEventArgs* args) {
  CoString uri;
  ComPtr<ICoreWebView2Deferral> deferral;
  args->get_Uri(uri.Out());
  if (FAILED(args->GetDeferral(deferral.Out()))) return;
  Question question;
  question.title = L"Sign in to " + Who(uri.c_str());
  if (!std::wstring_view(uri.c_str()).starts_with(L"https://")) {
    question.text = L"This connection is not private: others may see the password.";
  }
  question.fields.push_back({.label = L"User name", .text = {}});
  question.fields.push_back({.label = L"Password", .text = {}, .secret = true});
  question.buttons = {L"Sign in", L"Cancel"};
  question.loading = true;
  callbacks_.ask(
      std::move(question),
      [deferral, kept = ComPtr<ICoreWebView2BasicAuthenticationRequestedEventArgs>::Share(args)](
          std::optional<Answer> answer) {
        ComPtr<ICoreWebView2BasicAuthenticationResponse> response;
        if (answer && answer->button == 0 && answer->fields.size() == 2 &&
            SUCCEEDED(kept->get_Response(response.Out())) && response) {
          response->put_UserName(answer->fields[0].c_str());
          response->put_Password(answer->fields[1].c_str());
        } else {
          kept->put_Cancel(TRUE);
        }
        if (answer) WipeFields(*answer);
        deferral->Complete();
      });
}

void Prompts::SubscribeOutside() {
  const auto view18 = SILL_AS(view_, ICoreWebView2_18);
  if (!view18) return;
  EventRegistrationToken token;
  view18->add_LaunchingExternalUriScheme(
      SILL_CALLBACK(LaunchingExternalUriSchemeEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) {
                      OnOutside(args);
                    })
          .get(),
      &token);
}

void Prompts::OnOutside(ICoreWebView2LaunchingExternalUriSchemeEventArgs* args) {
  CoString uri;
  CoString origin;
  args->get_Uri(uri.Out());
  args->get_InitiatingOrigin(origin.Out());
  args->put_Cancel(TRUE);  // otherwise the engine asks too, and opens it
  const std::wstring address = uri.c_str();
  const std::wstring program = ProgramFor(SchemeOf(address));
  if (outside_refused_ || address.size() > kMaxOutsideUri || program.empty()) return;
  Question question;
  question.title = L"Open " + program + L"?";
  question.text = Who(origin.c_str()) + L" wants to open a link of \"" + SchemeOf(address) +
                  L":\" outside Sill.";
  question.buttons = {L"Open", L"Cancel"};
  question.urgent = false;
  callbacks_.ask(std::move(question),
                 [this, alive = std::weak_ptr<int>(alive_), document = document_,
                  address](const std::optional<Answer>& answer) {
                   if (alive.expired()) return;
                   if (answer && answer->button == 0) {
                     callbacks_.open_outside(address);
                   } else if (document == document_) {
                     outside_refused_ = true;
                   }
                 });
}

void Prompts::SubscribeClientCertificates() {
  const auto view5 = SILL_AS(view_, ICoreWebView2_5);
  if (!view5) return;
  EventRegistrationToken token;
  view5->add_ClientCertificateRequested(
      SILL_CALLBACK(ClientCertificateRequestedEventHandler,
                    [this](ICoreWebView2*, ICoreWebView2ClientCertificateRequestedEventArgs* args) {
                      OnClientCertificate(args);
                    })
          .get(),
      &token);
}

void Prompts::OnClientCertificate(ICoreWebView2ClientCertificateRequestedEventArgs* args) {
  ComPtr<ICoreWebView2ClientCertificateCollection> list;
  UINT32 count = 0;
  CoString host;
  args->get_Host(host.Out());
  if (FAILED(args->get_MutuallyTrustedCertificates(list.Out())) ||
      FAILED(list->get_Count(&count))) {
    return;
  }
  if (count == 0) {
    args->put_Handled(TRUE);  // goes on without one
    return;
  }
  Question question;
  question.title = L"Choose a certificate";
  question.text = std::wstring(host.c_str()) + L" wants to know who you are.";
  for (UINT32 i = 0; i < count; ++i) {
    ComPtr<ICoreWebView2ClientCertificate> certificate;
    CoString name;
    CoString issuer;
    if (SUCCEEDED(list->GetValueAtIndex(i, certificate.Out()))) {
      certificate->get_DisplayName(name.Out());
      certificate->get_Issuer(issuer.Out());
    }
    question.choices.push_back(std::wstring(name.c_str()) + L" \u00B7 " + issuer.c_str());
  }
  question.buttons = {L"Use it", L"Without one"};
  question.loading = true;
  ComPtr<ICoreWebView2Deferral> deferral;
  if (FAILED(args->GetDeferral(deferral.Out()))) return;
  callbacks_.ask(
      std::move(question), [deferral, list,
                            kept = ComPtr<ICoreWebView2ClientCertificateRequestedEventArgs>::Share(
                                args)](const std::optional<Answer>& answer) {
        ComPtr<ICoreWebView2ClientCertificate> certificate;
        if (!answer) {
          kept->put_Cancel(TRUE);
        } else {
          if (answer->button == 0 && SUCCEEDED(list->GetValueAtIndex(
                                         static_cast<UINT32>(answer->choice), certificate.Out()))) {
            kept->put_SelectedCertificate(certificate.get());
          }
          kept->put_Handled(TRUE);
        }
        deferral->Complete();
      });
}

}  // namespace sill
