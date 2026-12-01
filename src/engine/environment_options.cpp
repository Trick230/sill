#include "engine/environment_options.h"

#include <algorithm>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

namespace sill {
namespace {

// Matches CORE_WEBVIEW_TARGET_PRODUCT_VERSION of the SDK pinned in tools/setup.ps1.
constexpr wchar_t kTargetVersion[] = L"158.0.4370.26";

HRESULT CopyString(const wchar_t* text, LPWSTR* out) {
  if (!out) return E_POINTER;
  const size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
  *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
  if (!*out) return E_OUTOFMEMORY;
  std::wmemcpy(*out, text, bytes / sizeof(wchar_t));
  return S_OK;
}

// Those of the user, the first one first, each with its family after it.
std::wstring UserLanguages() {
  wchar_t list[512]{};
  DWORD bytes = sizeof(list) - 2 * sizeof(wchar_t);  // always ends with two zeros
  if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\International\\User Profile", L"Languages",
                   RRF_RT_REG_MULTI_SZ, nullptr, list, &bytes) != ERROR_SUCCESS) {
    std::ranges::fill(list, wchar_t{});
    GetUserDefaultLocaleName(list, LOCALE_NAME_MAX_LENGTH);
  }
  std::vector<std::wstring> languages;
  const auto add = [&languages](std::wstring_view name) {
    const auto plain = [](wchar_t c) {
      return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
             c == L'-';
    };
    if (!name.empty() && std::ranges::all_of(name, plain) &&
        std::ranges::find(languages, name) == languages.end()) {
      languages.emplace_back(name);
    }
  };
  for (const wchar_t* name = list; *name; name += std::wcslen(name) + 1) {
    const std::wstring_view whole = name;
    add(whole);
    add(whole.substr(0, whole.find(L'-')));
  }
  add(L"en-US");
  add(L"en");
  std::wstring out;
  for (const std::wstring& language : languages) (out += out.empty() ? L"" : L",") += language;
  return out;
}

class EnvironmentOptions final : public ICoreWebView2EnvironmentOptions,
                                 public ICoreWebView2EnvironmentOptions6,
                                 public ICoreWebView2EnvironmentOptions8 {
 public:
  explicit EnvironmentOptions(bool extensions) : extensions_(extensions) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (iid == IID_IUnknown || iid == IID_ICoreWebView2EnvironmentOptions) {
      *out = static_cast<ICoreWebView2EnvironmentOptions*>(this);
    } else if (iid == IID_ICoreWebView2EnvironmentOptions6) {
      *out = static_cast<ICoreWebView2EnvironmentOptions6*>(this);
    } else if (iid == IID_ICoreWebView2EnvironmentOptions8) {
      *out = static_cast<ICoreWebView2EnvironmentOptions8*>(this);
    } else {
      *out = nullptr;
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&references_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG left = InterlockedDecrement(&references_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }

  HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override {
    // The language below would also be the one that sites are asked for.
    // Pages are printed with the dialog of Windows.
    return CopyString((L"--disable-print-preview --accept-lang=" + UserLanguages()).c_str(), value);
  }
  HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override {
    return CopyString(L"en-US", value);
  }  // as Sill is
  HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override {
    return CopyString(kTargetVersion, value);
  }
  HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override {
    *allow = FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE get_AreBrowserExtensionsEnabled(BOOL* value) override {
    *value = extensions_;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE put_AreBrowserExtensionsEnabled(BOOL) override { return E_NOTIMPL; }
  // As in Windows 11: thin, over the page, wider under the pointer.
  HRESULT STDMETHODCALLTYPE get_ScrollBarStyle(COREWEBVIEW2_SCROLLBAR_STYLE* value) override {
    *value = COREWEBVIEW2_SCROLLBAR_STYLE_FLUENT_OVERLAY;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE put_ScrollBarStyle(COREWEBVIEW2_SCROLLBAR_STYLE) override {
    return E_NOTIMPL;
  }

 private:
  ~EnvironmentOptions() = default;

  BOOL extensions_;
  LONG references_ = 1;
};

}  // namespace

ComPtr<ICoreWebView2EnvironmentOptions> MakeEnvironmentOptions(bool extensions) {
  return ComPtr<ICoreWebView2EnvironmentOptions>::Attach(new EnvironmentOptions(extensions));
}

}  // namespace sill
