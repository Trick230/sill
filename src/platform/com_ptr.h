// Owns a COM object.
#pragma once

#include <windows.h>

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

}  // namespace sill
