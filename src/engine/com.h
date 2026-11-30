// Minimal COM helpers: a smart pointer and lambda-based WebView2 callbacks.
#pragma once
#include <windows.h>
#include <WebView2.h>
#include <utility>

template <class T>
class ComPtr {
  T* p_ = nullptr;

 public:
  ComPtr() = default;
  ComPtr(const ComPtr& o) : p_(o.p_) {
    if (p_) p_->AddRef();
  }
  ComPtr(ComPtr&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  ComPtr& operator=(ComPtr o) noexcept {
    std::swap(p_, o.p_);
    return *this;
  }
  ~ComPtr() { reset(); }
  static ComPtr attach(T* p) {
    ComPtr r;
    r.p_ = p;
    return r;
  }
  static ComPtr copy(T* p) {
    if (p) p->AddRef();
    return attach(p);
  }
  void reset() {
    if (T* p = std::exchange(p_, nullptr)) p->Release();
  }
  T* get() const { return p_; }
  T* operator->() const { return p_; }
  explicit operator bool() const { return p_ != nullptr; }
  T** put() {
    reset();
    return &p_;
  }
  template <class U>
  ComPtr<U> as(REFIID iid) const {
    U* u = nullptr;
    if (p_) p_->QueryInterface(iid, reinterpret_cast<void**>(&u));
    return ComPtr<U>::attach(u);
  }
};

// QueryInterface using the IIDs the WebView2 SDK defines in its header.
#define SILL_AS(ptr, Iface) ((ptr).template as<Iface>(IID_##Iface))

template <class I, const IID& Iid, class F, class Sig>
struct Callback;

template <class I, const IID& Iid, class F, class... A>
struct Callback<I, Iid, F, HRESULT (STDMETHODCALLTYPE I::*)(A...)> final : I {
  F f;
  LONG refs = 1;
  explicit Callback(F fn) : f(std::move(fn)) {}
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
  HRESULT STDMETHODCALLTYPE Invoke(A... a) override {
    f(a...);
    return S_OK;
  }
};

template <class I, const IID& Iid, class F>
ComPtr<I> makeCallback(F f) {
  return ComPtr<I>::attach(new Callback<I, Iid, F, decltype(&I::Invoke)>(std::move(f)));
}

// SILL_CB(NavigationStartingEventHandler, lambda).get() is a ready handler.
#define SILL_CB(Name, ...) \
  makeCallback<ICoreWebView2##Name, IID_ICoreWebView2##Name>(__VA_ARGS__)

// Owns a string returned by WebView2.
struct CoString {
  LPWSTR p = nullptr;
  CoString() = default;
  CoString(const CoString&) = delete;
  CoString& operator=(const CoString&) = delete;
  ~CoString() { CoTaskMemFree(p); }
  const wchar_t* c_str() const { return p ? p : L""; }
};
