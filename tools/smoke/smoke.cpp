// Toolchain check: opens a window, loads a page in WebView2, exits 0 on success.
#include <windows.h>

#include <WebView2.h>

#include <string>

static ICoreWebView2Controller* g_controller;
static HWND g_hwnd;

template <class I, const IID& Iid, class F>
struct Handler : I {
  F f;
  LONG refs = 1;
  explicit Handler(F fn) : f(fn) {}
  virtual ~Handler() = default;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (id == IID_IUnknown || id == Iid) {
      *out = this;
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG n = InterlockedDecrement(&refs);
    if (!n) delete this;
    return n;
  }
};

#define SILL_HANDLER(Name, A, B)                                                  \
  template <class F>                                                              \
  struct Name##T : Handler<ICoreWebView2##Name, IID_ICoreWebView2##Name, F> {     \
    using Handler<ICoreWebView2##Name, IID_ICoreWebView2##Name, F>::Handler;      \
    HRESULT STDMETHODCALLTYPE Invoke(A a, B b) override { return this->f(a, b); } \
  };
SILL_HANDLER(CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*)
SILL_HANDLER(CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*)
SILL_HANDLER(NavigationCompletedEventHandler, ICoreWebView2*,
             ICoreWebView2NavigationCompletedEventArgs*)

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = inst;
  wc.lpszClassName = L"SillSmoke";
  RegisterClassW(&wc);
  g_hwnd = CreateWindowW(L"SillSmoke", L"Sill smoke", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, nullptr, nullptr, inst, nullptr);
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring udf(exe);
  udf.resize(udf.find_last_of(L'\\'));
  udf += L"\\smoke-profile";

  auto onNav = [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* e) -> HRESULT {
    BOOL ok = FALSE;
    e->get_IsSuccess(&ok);
    PostQuitMessage(ok ? 0 : 4);
    return S_OK;
  };
  auto onController = [onNav](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
    if (FAILED(hr)) {
      PostQuitMessage(3);
      return hr;
    }
    g_controller = c;
    c->AddRef();
    RECT r;
    GetClientRect(g_hwnd, &r);
    c->put_Bounds(r);
    ICoreWebView2* view = nullptr;
    c->get_CoreWebView2(&view);
    EventRegistrationToken t;
    auto* h = new NavigationCompletedEventHandlerT<decltype(onNav)>(onNav);
    view->add_NavigationCompleted(h, &t);
    h->Release();
    view->Navigate(L"https://example.com/");
    view->Release();
    return S_OK;
  };
  auto onEnv = [onController](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
    if (FAILED(hr)) {
      PostQuitMessage(2);
      return hr;
    }
    auto* h =
        new CreateCoreWebView2ControllerCompletedHandlerT<decltype(onController)>(onController);
    hr = env->CreateCoreWebView2Controller(g_hwnd, h);
    h->Release();
    return hr;
  };
  auto* h = new CreateCoreWebView2EnvironmentCompletedHandlerT<decltype(onEnv)>(onEnv);
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.c_str(), nullptr, h);
  h->Release();
  if (FAILED(hr)) return 1;
  SetTimer(nullptr, 0, 30000, [](HWND, UINT, UINT_PTR, DWORD) { PostQuitMessage(5); });
  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0)) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  if (g_controller) {
    g_controller->Close();
    g_controller->Release();
  }
  return static_cast<int>(m.wParam);
}
