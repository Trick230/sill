#include "platform/consent.h"

#include <roapi.h>
#include <winstring.h>

#include <memory>
#include <utility>

#include "platform/com_ptr.h"

namespace sill {
namespace {

// Not in the headers of this compiler: the way a desktop window asks for it, with its owner.
struct IUserConsentVerifierInterop : public IInspectable {
 public:
  virtual HRESULT STDMETHODCALLTYPE RequestVerificationForWindowAsync(HWND window, HSTRING message,
                                                                      REFIID riid,
                                                                      void** operation) = 0;
};

// IAsyncOperation<UserConsentVerificationResult>, as far as it is used here.
struct IConsentOperation : public IInspectable {
 public:
  virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetResults(int* result) = 0;
};

// IAsyncInfo, whose status tells when it is done.
struct IOperationInfo : public IInspectable {
 public:
  virtual HRESULT STDMETHODCALLTYPE get_Id(unsigned* id) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_Status(int* status) = 0;
};

constexpr IID kInteropIid = {
    0x39E050C3, 0x4E74, 0x441A, {0x8D, 0xC0, 0xB8, 0x11, 0x04, 0xDF, 0x94, 0x9C}};
constexpr IID kOperationIid = {
    0xFD596FFD, 0x2318, 0x558F, {0x9D, 0xBE, 0xD2, 0x1D, 0xF4, 0x37, 0x64, 0xA5}};
constexpr IID kInfoIid = {
    0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr int kStarted = 0;
constexpr int kCompleted = 1;
constexpr int kVerified = 0;
constexpr int kDeviceNotPresent = 1;
constexpr int kNotConfigured = 2;
constexpr int kDisabledByPolicy = 3;
constexpr UINT kPollMs = 100;

class String {
 public:
  explicit String(const std::wstring& text) {
    WindowsCreateString(text.c_str(), static_cast<UINT32>(text.size()), &value_);
  }
  ~String() { WindowsDeleteString(value_); }
  String(const String&) = delete;
  String& operator=(const String&) = delete;
  HSTRING get() const { return value_; }

 private:
  HSTRING value_ = nullptr;
};

// The dialog is of Windows and does not block the window, so the answer is looked for now and then.
void Wait(UiThread& ui_thread, std::shared_ptr<ComPtr<IConsentOperation>> operation,
          std::function<void(Consent)> done) {
  ComPtr<IOperationInfo> info;
  int status = kCompleted + 1;  // an error, when it cannot be read
  if (SUCCEEDED((*operation)->QueryInterface(kInfoIid, reinterpret_cast<void**>(info.Out())))) {
    info->get_Status(&status);
  }
  if (status == kStarted) {
    ui_thread.PostDelayed(kPollMs, [&ui_thread, operation, done = std::move(done)]() mutable {
      Wait(ui_thread, std::move(operation), std::move(done));
    });
    return;
  }
  int result = -1;
  if (status == kCompleted) (*operation)->GetResults(&result);
  const bool no_way =
      result == kDeviceNotPresent || result == kNotConfigured || result == kDisabledByPolicy;
  done(result == kVerified ? Consent::kGiven : no_way ? Consent::kNoWay : Consent::kRefused);
}

}  // namespace

void AskConsent(UiThread& ui_thread, NativeWindow window, const std::wstring& message,
                std::function<void(Consent)> done) {
  ComPtr<IUserConsentVerifierInterop> interop;
  const String name(L"Windows.Security.Credentials.UI.UserConsentVerifier");
  const String text(message);
  auto operation = std::make_shared<ComPtr<IConsentOperation>>();
  if (FAILED(RoGetActivationFactory(name.get(), kInteropIid,
                                    reinterpret_cast<void**>(interop.Out()))) ||
      FAILED(interop->RequestVerificationForWindowAsync(
          window, text.get(), kOperationIid, reinterpret_cast<void**>(operation->Out())))) {
    done(Consent::kNoWay);
    return;
  }
  Wait(ui_thread, std::move(operation), std::move(done));
}

}  // namespace sill
