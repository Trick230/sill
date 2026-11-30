// Minimal COM helpers: a smart pointer, an owned string and lambda-based WebView2 callbacks.
#pragma once

#include <windows.h>

#include <WebView2.h>

#include <utility>

namespace sill {

template <class T>
class ComPtr {
 public:
  ComPtr() = default;
  ComPtr(const ComPtr& other) : ptr_(other.ptr_) {
    if (ptr_) ptr_->AddRef();
  }
  ComPtr(ComPtr&& other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {}
  ComPtr& operator=(ComPtr other) noexcept {
    std::swap(ptr_, other.ptr_);
    return *this;
  }
  ~ComPtr() { Reset(); }

  static ComPtr Attach(T* ptr) {
    ComPtr result;
    result.ptr_ = ptr;
    return result;
  }
  static ComPtr Share(T* ptr) {
    if (ptr) ptr->AddRef();
    return Attach(ptr);
  }

  void Reset() {
    if (T* ptr = std::exchange(ptr_, nullptr)) ptr->Release();
  }
  T* get() const { return ptr_; }
  T* operator->() const { return ptr_; }
  explicit operator bool() const { return ptr_ != nullptr; }
  T** Out() {
    Reset();
    return &ptr_;
  }
  template <class U>
  ComPtr<U> As(REFIID iid) const {
    U* result = nullptr;
    if (ptr_) ptr_->QueryInterface(iid, reinterpret_cast<void**>(&result));
    return ComPtr<U>::Attach(result);
  }

 private:
  T* ptr_ = nullptr;
};

// QueryInterface with the IIDs the WebView2 SDK defines in its header.
#define SILL_AS(ptr, Interface) ((ptr).As<Interface>(IID_##Interface))

// Owns a string returned by WebView2.
class CoString {
 public:
  CoString() = default;
  CoString(const CoString&) = delete;
  CoString& operator=(const CoString&) = delete;
  ~CoString() { CoTaskMemFree(ptr_); }
  LPWSTR* Out() { return &ptr_; }
  const wchar_t* c_str() const { return ptr_ ? ptr_ : L""; }

 private:
  LPWSTR ptr_ = nullptr;
};

template <class Interface, const IID& kIid, class Function, class Signature>
class Callback;

template <class Interface, const IID& kIid, class Function, class... Args>
class Callback<Interface, kIid, Function, HRESULT (STDMETHODCALLTYPE Interface::*)(Args...)> final
    : public Interface {
 public:
  explicit Callback(Function function) : function_(std::move(function)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (iid == IID_IUnknown || iid == kIid) {
      *out = this;
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(InterlockedIncrement(&references_));
  }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG left = InterlockedDecrement(&references_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }
  HRESULT STDMETHODCALLTYPE Invoke(Args... args) override {
    function_(args...);
    return S_OK;
  }

 private:
  Function function_;
  LONG references_ = 1;
};

template <class Interface, const IID& kIid, class Function>
ComPtr<Interface> MakeCallback(Function function) {
  return ComPtr<Interface>::Attach(
      new Callback<Interface, kIid, Function, decltype(&Interface::Invoke)>(std::move(function)));
}

// SILL_CALLBACK(NavigationStartingEventHandler, lambda).get() is a ready handler.
#define SILL_CALLBACK(Name, ...) \
  ::sill::MakeCallback<ICoreWebView2##Name, IID_ICoreWebView2##Name>(__VA_ARGS__)

}  // namespace sill
