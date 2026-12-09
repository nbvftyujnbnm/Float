// Minimal COM helpers (no WRL / WIL, so MSVC and MinGW both work).
#pragma once
#include <windows.h>
#include <unknwn.h>
#include <cstddef>
#include <functional>
#include <utility>

template <class T>
class ComPtr {
 public:
  ComPtr() = default;
  ComPtr(std::nullptr_t) {}
  ComPtr(const ComPtr& o) : p_(o.p_) { if (p_) p_->AddRef(); }
  ComPtr(ComPtr&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  ~ComPtr() { Reset(); }
  ComPtr& operator=(ComPtr o) noexcept { std::swap(p_, o.p_); return *this; }

  // Takes a new reference to p.
  static ComPtr Ref(T* p) { ComPtr c; c.p_ = p; if (p) p->AddRef(); return c; }
  // Adopts an existing reference.
  static ComPtr Adopt(T* p) { ComPtr c; c.p_ = p; return c; }

  void Reset() { if (p_) { T* p = p_; p_ = nullptr; p->Release(); } }
  T* Get() const { return p_; }
  T** Put() { Reset(); return &p_; }
  T* operator->() const { return p_; }
  explicit operator bool() const { return p_ != nullptr; }

  template <class U>
  ComPtr<U> As() const {
    ComPtr<U> r;
    if (p_) p_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(r.Put()));
    return r;
  }

 private:
  T* p_ = nullptr;
};

// Every WebView2 handler interface has exactly one method, Invoke(...).
// Callback<I>(lambda) builds a ref-counted implementation of I around it.
namespace detail {
template <class I, class... A>
class Handler final : public I {
 public:
  explicit Handler(std::function<HRESULT(A...)> fn) : fn_(std::move(fn)) {}
  virtual ~Handler() = default;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(I))) {
      *out = static_cast<I*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return (ULONG)r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(A... a) override { return fn_ ? fn_(a...) : S_OK; }

 private:
  LONG ref_ = 1;
  std::function<HRESULT(A...)> fn_;
};

template <class I, class M> struct HandlerFor;
template <class I, class C, class... A>
struct HandlerFor<I, HRESULT (STDMETHODCALLTYPE C::*)(A...)> {
  using type = Handler<I, A...>;
};
}  // namespace detail

template <class I, class F>
ComPtr<I> Callback(F&& fn) {
  using H = typename detail::HandlerFor<I, decltype(&I::Invoke)>::type;
  return ComPtr<I>::Adopt(new H(std::forward<F>(fn)));
}

// Owns a CoTaskMemAlloc'ed string returned by a WebView2 getter.
class CoStr {
 public:
  CoStr() = default;
  CoStr(const CoStr&) = delete;
  CoStr& operator=(const CoStr&) = delete;
  ~CoStr() { if (s_) CoTaskMemFree(s_); }
  LPWSTR* Put() { if (s_) { CoTaskMemFree(s_); s_ = nullptr; } return &s_; }
  const wchar_t* Get() const { return s_ ? s_ : L""; }

 private:
  LPWSTR s_ = nullptr;
};
