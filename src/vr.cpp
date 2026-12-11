// Float in VR: the window as a SteamVR overlay (ROADMAP V-1, V-2).
//
// V-1  The window's picture comes from Windows.Graphics.Capture as a D3D11
//      texture: no copy through the CPU, and a new frame only when the window
//      changed (a video's frame rate, not the headset's).
// V-2  The texture is handed to SteamVR's IVROverlay. SteamVR's own vrclient
//      DLL is found and loaded the way openvr_api.dll does it, so Float stays
//      one exe and nothing VR-related is loaded until VR is turned on.
// V-3  The same texture is a tab in SteamVR's dashboard. The controller's laser
//      on either overlay arrives as mouse events, which go to the page through
//      the DevTools protocol (Input.dispatchMouseEvent): the page gets real,
//      trusted input without moving the desktop's cursor. Under the page, the
//      tab has a toolbar (drawn with GDI, copied in on the GPU), and SteamVR's
//      keyboard types into the address bar or a text field the laser clicked.
//
// Everything here runs on the UI thread, polled by a timer (kVrTimer).

#include "app.h"
#include "resource.h"

#ifdef FLOAT_VR

#include <d3d11.h>
#include <dxgi1_2.h>
#include <inspectable.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winstring.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "kana.h"
#include "kanji.h"
#include "version.h"
#include "vr_bench.h"
#include "vr_pose.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include <openvr.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace {

// ---- Windows.Graphics.Capture, declared here (ABI as in the Windows SDK) -----
// Declared by hand so that MSVC and MinGW (whose headers lack most of these)
// build the same code. IIDs and method order: Windows.Graphics.Capture.idl.
struct SizeInt32 { int32_t Width, Height; };

const IID kIID_GraphicsCaptureItemInterop = {0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}};
const IID kIID_GraphicsCaptureItem = {0x79c3f95b, 0x31f7, 0x4ec2, {0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60}};
const IID kIID_FramePoolStatics2 = {0x589b103f, 0x6bbc, 0x5df5, {0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5}};
const IID kIID_CaptureSession2 = {0x2c39ae40, 0x7d2e, 0x5044, {0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e}};
const IID kIID_CaptureSession3 = {0xf2cdd966, 0x22ae, 0x5ea1, {0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe}};
// Windows 11 24H2 (UniversalApiContract 19): MinUpdateInterval; a frame's dirty regions.
const IID kIID_CaptureSession5 = {0x67c0ea62, 0x1f85, 0x5061, {0x92, 0x5a, 0x23, 0x9b, 0xe0, 0xac, 0x09, 0xcb}};
const IID kIID_CaptureFrame2 = {0x37869cfa, 0x2b48, 0x5ebf, {0x9a, 0xfb, 0xdf, 0xfd, 0x80, 0x5d, 0xef, 0xdb}};
const IID kIID_Closable = {0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}};
const IID kIID_DxgiInterfaceAccess = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};
const int32_t kPixelFormatB8G8R8A8 = 87;  // DirectXPixelFormat::B8G8R8A8UIntNormalized

struct IGraphicsCaptureItemInterop : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND window, REFIID iid, void** result) = 0;
  virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(HMONITOR monitor, REFIID iid, void** result) = 0;
};
struct IDirect3DDxgiInterfaceAccess : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** object) = 0;
};
struct ICaptureSession : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};
struct ICaptureSession2 : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(boolean* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(boolean value) = 0;
};
struct ICaptureSession3 : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_IsBorderRequired(boolean* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE put_IsBorderRequired(boolean value) = 0;
};
struct ICaptureSession5 : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(int64_t* value) = 0;  // TimeSpan: 100 ns units
  virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(int64_t value) = 0;
};
struct RectInt32 { int32_t X, Y, Width, Height; };
struct IRectVectorView : IInspectable {  // IVectorView<RectInt32>
  virtual HRESULT STDMETHODCALLTYPE GetAt(uint32_t index, RectInt32* item) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_Size(uint32_t* size) = 0;
  virtual HRESULT STDMETHODCALLTYPE IndexOf(RectInt32 value, uint32_t* index, boolean* found) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetMany(uint32_t start, uint32_t capacity, RectInt32* items, uint32_t* actual) = 0;
};
struct ICaptureFrame2 : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_DirtyRegions(IRectVectorView** value) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_DirtyRegionMode(int32_t* value) = 0;
};
struct ICaptureFrame : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable** value) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(int64_t* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_ContentSize(SizeInt32* value) = 0;
};
struct IFramePool : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectable* device, int32_t format, int32_t buffers, SizeInt32 size) = 0;
  virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(ICaptureFrame** result) = 0;
  virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(IUnknown* handler, EventRegistrationToken* token) = 0;
  virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(EventRegistrationToken token) = 0;
  virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IInspectable* item, ICaptureSession** result) = 0;
  virtual HRESULT STDMETHODCALLTYPE get_DispatcherQueue(IInspectable** value) = 0;
};
// TypedEventHandler<Direct3D11CaptureFramePool, IInspectable>: the IID WinRT
// derives for it (pinterface signature, UUID v5), and IAgileObject: callable
// from any thread, as the free-threaded pool calls it.
const IID kIID_FrameArrivedHandler = {0x51a947f7, 0x79cf, 0x5a3e, {0xa3, 0xa5, 0x12, 0x89, 0xcf, 0xa6, 0xdf, 0xe8}};
const IID kIID_AgileObject = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
struct IFramePoolStatics2 : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectable* device, int32_t format, int32_t buffers,
                                                       SizeInt32 size, IFramePool** result) = 0;
};
struct IClosable : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <class T>
void Release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

void Close(IUnknown* p) {  // WinRT objects that hold resources: Close() before Release()
  IClosable* c = nullptr;
  if (p && SUCCEEDED(p->QueryInterface(kIID_Closable, reinterpret_cast<void**>(&c))) && c) {
    c->Close();
    c->Release();
  }
}

// Functions from system DLLs, looked up only when VR is turned on.
template <class F>
F Proc(const wchar_t* dll, const char* name) {
  HMODULE m = GetModuleHandleW(dll);
  if (!m) m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}

HRESULT ActivationFactory(const wchar_t* cls, REFIID iid, void** out) {
  using CreateRef = HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
  using GetFactory = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
  auto createRef = Proc<CreateRef>(L"combase.dll", "WindowsCreateStringReference");
  auto getFactory = Proc<GetFactory>(L"combase.dll", "RoGetActivationFactory");
  if (!createRef || !getFactory) return E_NOTIMPL;
  HSTRING_HEADER header;
  HSTRING name = nullptr;
  HRESULT hr = createRef(cls, (UINT32)wcslen(cls), &header, &name);
  return FAILED(hr) ? hr : getFactory(name, iid, out);
}

std::wstring Hr(const wchar_t* what, HRESULT hr) {
  wchar_t b[24];
  wsprintfW(b, L" (0x%08lX)", (unsigned long)hr);  // user32: no CRT printf in the exe
  return what + std::wstring(b);
}

// ---- V-1: the window as a texture -------------------------------------------

// The pool's FrameArrived, on the pool's own thread: one message to the window
// (WM_APP_VRFRAME), not one per frame. The window takes all there are, then
// Taken() lets the next frame post again.
class FrameSignal final : public IUnknown {
 public:
  FrameSignal(HWND hwnd, UINT msg) : hwnd_(hwnd), msg_(msg) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (!out) return E_POINTER;
    if (iid == __uuidof(IUnknown) || iid == kIID_FrameArrivedHandler || iid == kIID_AgileObject) {
      *out = static_cast<IUnknown*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs_);
    if (!n) delete this;
    return (ULONG)n;
  }
  // The delegate's Invoke(sender, args): the slot after IUnknown's.
  virtual HRESULT STDMETHODCALLTYPE Invoke(IFramePool*, IInspectable*) {
    if (!InterlockedExchange(&posted_, 1) && !PostMessageW(hwnd_, msg_, 0, 0)) InterlockedExchange(&posted_, 0);
    return S_OK;
  }
  void Taken() { InterlockedExchange(&posted_, 0); }

 private:
  HWND hwnd_;
  UINT msg_;
  LONG refs_ = 1;
  LONG posted_ = 0;
};

class WindowCapture {
 public:
  ~WindowCapture() { Stop(); }

  bool Start(HWND hwnd, int adapterIndex, std::wstring* error) {
    Stop();
    using CreateFactory = HRESULT(WINAPI*)(REFIID, void**);
    using CreateDevice = decltype(&D3D11CreateDevice);
    using WrapDevice = HRESULT(WINAPI*)(IDXGIDevice*, IInspectable**);
    auto createFactory = Proc<CreateFactory>(L"dxgi.dll", "CreateDXGIFactory1");
    auto createDevice = Proc<CreateDevice>(L"d3d11.dll", "D3D11CreateDevice");
    auto wrapDevice = Proc<WrapDevice>(L"d3d11.dll", "CreateDirect3D11DeviceFromDXGIDevice");
    if (!createDevice || !wrapDevice) return Fail(error, L"Direct3D 11 がありません");

    // The headset's GPU when SteamVR names one: the overlay texture stays on it.
    IDXGIAdapter1* adapter = nullptr;
    IDXGIFactory1* factory = nullptr;
    if (adapterIndex >= 0 && createFactory &&
        SUCCEEDED(createFactory(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
      factory->EnumAdapters1((UINT)adapterIndex, &adapter);
    Release(factory);
    HRESULT hr = createDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                              D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device_,
                              nullptr, &context_);
    if (FAILED(hr) && !adapter)  // no GPU driver (a VM): the software rasterizer
      hr = createDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                        D3D11_SDK_VERSION, &device_, nullptr, &context_);
    Release(adapter);
    if (FAILED(hr)) return Fail(error, Hr(L"D3D11 デバイスを作れません", hr));

    IDXGIDevice* dxgi = nullptr;
    hr = device_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi));
    if (SUCCEEDED(hr)) hr = wrapDevice(dxgi, &winrtDevice_);
    Release(dxgi);
    if (FAILED(hr)) return Fail(error, Hr(L"WinRT のデバイスを作れません", hr));

    IGraphicsCaptureItemInterop* interop = nullptr;
    hr = ActivationFactory(L"Windows.Graphics.Capture.GraphicsCaptureItem", kIID_GraphicsCaptureItemInterop,
                           reinterpret_cast<void**>(&interop));
    if (SUCCEEDED(hr)) hr = interop->CreateForWindow(hwnd, kIID_GraphicsCaptureItem, reinterpret_cast<void**>(&item_));
    Release(interop);
    if (FAILED(hr)) return Fail(error, Hr(L"窓の取り込み（Windows.Graphics.Capture）が使えません", hr));

    hwnd_ = hwnd;
    adapter_ = adapterIndex;
    return OpenSession(error);
  }

  // The frame pool (two buffers of the window's size) and the session on it, started.
  bool OpenSession(std::wstring* error) {
    HWND hwnd = hwnd_;
    RECT r{};
    GetWindowRect(hwnd, &r);
    size_ = {std::max<int32_t>(1, r.right - r.left), std::max<int32_t>(1, r.bottom - r.top)};
    IFramePoolStatics2* statics = nullptr;
    HRESULT hr = ActivationFactory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", kIID_FramePoolStatics2,
                                   reinterpret_cast<void**>(&statics));
    // Free-threaded: no DispatcherQueue needed; frames are polled (Next).
    if (SUCCEEDED(hr)) hr = statics->CreateFreeThreaded(winrtDevice_, kPixelFormatB8G8R8A8, 2, size_, &pool_);
    Release(statics);
    if (SUCCEEDED(hr)) hr = pool_->CreateCaptureSession(item_, &session_);
    if (FAILED(hr)) return Fail(error, Hr(L"取り込みを始められません", hr));
    // Told of each frame (else polled: the timer stays fast).
    signal_ = new FrameSignal(hwnd, WM_APP_VRFRAME);
    signaled_ = SUCCEEDED(pool_->add_FrameArrived(signal_, &token_));
    ICaptureSession2* s2 = nullptr;  // Windows 10 2004+: no mouse cursor in the picture
    if (SUCCEEDED(session_->QueryInterface(kIID_CaptureSession2, reinterpret_cast<void**>(&s2)))) {
      s2->put_IsCursorCaptureEnabled(false);
      s2->Release();
    }
    ICaptureSession3* s3 = nullptr;  // Windows 11: no yellow border around the window
    if (SUCCEEDED(session_->QueryInterface(kIID_CaptureSession3, reinterpret_cast<void**>(&s3)))) {
      s3->put_IsBorderRequired(false);
      s3->Release();
    }
    // #13 P2, Windows 11 24H2: frames no more often than asked (SetInterval); its own default kept.
    interval_ = defaultInterval_ = -1;
    if (SUCCEEDED(session_->QueryInterface(kIID_CaptureSession5, reinterpret_cast<void**>(&s5_))) &&
        FAILED(s5_->get_MinUpdateInterval(&defaultInterval_)))
      Release(s5_);
    interval_ = defaultInterval_;
    hr = session_->StartCapture();
    if (FAILED(hr)) return Fail(error, Hr(L"取り込みを始められません", hr));
    return true;
  }

  // The session and the frame pool let go (the device, the window's item and the texture stay).
  void CloseSession() {
    Drop(kept_);
    if (pool_ && signaled_) pool_->remove_FrameArrived(token_);
    signaled_ = false;
    Release(signal_);
    Release(s5_);
    interval_ = defaultInterval_ = -1;
    Close(session_);
    Release(session_);
    Close(pool_);
    Release(pool_);
  }

  // #13 P2: a long rest (the page not drawn, no frames): the pool's two buffers
  // of the window's size go from the GPU. The texture SteamVR was given stays.
  void Pause() {
    if (!pool_ || paused_) return;
    CloseSession();
    paused_ = true;
  }
  bool Paused() const { return paused_; }

  // Taken up again (a new pool and session, the same device and texture); if
  // that fails, the capture started anew (a new device and texture).
  bool Resume(std::wstring* error) {
    if (!paused_) return true;
    paused_ = false;
    if (OpenSession(error)) return true;
    return hwnd_ && Start(hwnd_, adapter_, error);
  }

  // #13 P2: no more than one frame in ms (0: Windows' own default), where Windows
  // can (MinUpdateInterval). Whether it can.
  bool SetInterval(double ms) {
    if (!s5_) return false;
    int64_t want = ms > 0 ? (int64_t)(ms * 10000) : defaultInterval_;
    if (want != interval_ && SUCCEEDED(s5_->put_MinUpdateInterval(want))) interval_ = want;
    return true;
  }
  double IntervalMs() const { return s5_ && interval_ >= 0 ? interval_ / 10000.0 : -1; }
  bool IntervalSupported() const { return s5_ != nullptr; }

  // #13 P2: the frames' changed parts added up (while measuring), Windows 11 24H2.
  void MeasureDirty(bool on) { measureDirty_ = on; }
  uint64_t DirtyArea() const { return dirtyArea_; }
  uint64_t FrameArea() const { return frameArea_; }

  void Stop() {
    CloseSession();
    paused_ = false;
    signals_ = 0;
    Release(item_);
    Release(winrtDevice_);
    Release(texture_);
    Release(context_);
    Release(device_);
    frames_ = 0;
    arrived_ = 0;
  }

  // The newest frame since the last call, copied into a texture that stays
  // valid until the next call that returns one; null when nothing changed.
  // V-4: copy false (nobody sees it now) keeps the newest frame uncopied, for
  // the next call that copies if none newer comes by then (one of the pool's
  // two buffers; the other takes the next frame). A new size is copied anyway.
  ID3D11Texture2D* Next(bool copy = true) {
    if (!Pending()) return nullptr;
    SizeInt32 content{};
    kept_->get_ContentSize(&content);
    bool resized = content.Width > 0 && content.Height > 0 &&
                   (content.Width != size_.Width || content.Height != size_.Height);
    if (!copy && !resized) return nullptr;
    ICaptureFrame* frame = kept_;
    kept_ = nullptr;
    ID3D11Texture2D* result = nullptr;
    IInspectable* surface = nullptr;
    IDirect3DDxgiInterfaceAccess* access = nullptr;
    ID3D11Texture2D* source = nullptr;
    if (SUCCEEDED(frame->get_Surface(&surface)) && surface &&
        SUCCEEDED(surface->QueryInterface(kIID_DxgiInterfaceAccess, reinterpret_cast<void**>(&access))) &&
        SUCCEEDED(access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&source)))) {
      D3D11_TEXTURE2D_DESC d{};
      source->GetDesc(&d);
      if (content.Width > 0 && content.Height > 0) {  // the window may be smaller than the buffer
        d.Width = std::min<UINT>(d.Width, (UINT)content.Width);
        d.Height = std::min<UINT>(d.Height, (UINT)content.Height);
      }
      if (EnsureTexture(d.Width, d.Height, d.Format)) {
        D3D11_BOX box{0, 0, 0, d.Width, d.Height, 1};
        context_->CopySubresourceRegion(texture_, 0, 0, 0, 0, source, 0, &box);
        result = texture_;
        ++frames_;
      }
    }
    Release(source);
    Release(access);
    Release(surface);
    Drop(frame);
    // The window was resized: buffers of the new size from now on.
    if (resized) {
      size_ = content;
      pool_->Recreate(winrtDevice_, kPixelFormatB8G8R8A8, 2, size_);
    }
    return result;
  }

  // A frame not copied yet: a new one (taken from the pool, the newest), or the kept one.
  bool Pending() {
    if (!pool_) return false;
    ICaptureFrame* newer = nullptr;
    while (SUCCEEDED(pool_->TryGetNextFrame(&newer)) && newer) {  // skip to the newest
      if (measureDirty_) AddDirty(newer);
      Drop(kept_);
      kept_ = newer;
      newer = nullptr;
      ++arrived_;
    }
    return kept_ != nullptr;
  }

  // FrameArrived's message came: the next frame may post again.
  void Taken() {
    if (!signal_) return;
    signal_->Taken();
    ++signals_;
  }
  bool Signaled() const { return signaled_; }  // frames come by FrameArrived (else: poll)
  unsigned Signals() const { return signals_; }

  // One pixel of the last frame, read back to the CPU (self-test only): 0xAARRGGBB, or 0.
  DWORD Pixel(UINT x, UINT y) {
    if (!texture_ || x >= texW_ || y >= texH_) return 0;
    D3D11_TEXTURE2D_DESC d{};
    texture_->GetDesc(&d);
    d.Width = d.Height = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &staging))) return 0;
    D3D11_BOX box{x, y, 0, x + 1, y + 1, 1};
    context_->CopySubresourceRegion(staging, 0, 0, 0, 0, texture_, 0, &box);
    DWORD px = 0;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(context_->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
      px = *static_cast<const uint32_t*>(m.pData);  // B8G8R8A8 in memory = 0xAARRGGBB
      context_->Unmap(staging, 0);
    }
    staging->Release();
    return px;
  }

  ID3D11Device* Device() const { return device_; }
  ID3D11DeviceContext* Context() const { return context_; }
  unsigned Frames() const { return frames_; }      // copied
  unsigned Arrived() const { return arrived_; }    // taken from the pool (copied or not)
  ID3D11Texture2D* Texture() const { return texture_; }
  SIZE TextureSize() const { return SIZE{(LONG)texW_, (LONG)texH_}; }

 private:
  static void Drop(ICaptureFrame*& f) {  // back to the pool
    if (!f) return;
    Close(f);
    f->Release();
    f = nullptr;
  }

  void AddDirty(ICaptureFrame* f) {
    ICaptureFrame2* f2 = nullptr;
    IRectVectorView* view = nullptr;
    SizeInt32 c{};
    uint32_t n = 0;
    if (SUCCEEDED(f->QueryInterface(kIID_CaptureFrame2, reinterpret_cast<void**>(&f2))) &&
        SUCCEEDED(f2->get_DirtyRegions(&view)) && view && SUCCEEDED(view->get_Size(&n)) &&
        SUCCEEDED(f->get_ContentSize(&c)) && c.Width > 0 && c.Height > 0) {
      std::vector<RectInt32> got(n);
      uint32_t read = 0;
      if (n) view->GetMany(0, n, got.data(), &read);
      std::vector<vrbench::Rect> rects;
      for (uint32_t i = 0; i < read && i < n; ++i) rects.push_back({got[i].X, got[i].Y, got[i].Width, got[i].Height});
      dirtyArea_ += vrbench::AreaInside(rects, c.Width, c.Height);
      frameArea_ += (uint64_t)c.Width * (uint64_t)c.Height;
    }
    Release(view);
    Release(f2);
  }

  bool Fail(std::wstring* error, const std::wstring& what) {
    if (error) *error = what;
    Stop();
    return false;
  }

  bool EnsureTexture(UINT w, UINT h, DXGI_FORMAT format) {
    if (texture_ && w == texW_ && h == texH_) return true;
    Release(texture_);
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &texture_))) return false;
    texW_ = w;
    texH_ = h;
    return true;
  }

  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
  IInspectable* winrtDevice_ = nullptr;
  IInspectable* item_ = nullptr;
  IFramePool* pool_ = nullptr;
  ICaptureSession* session_ = nullptr;
  ICaptureSession5* s5_ = nullptr;   // Windows 11 24H2
  int64_t interval_ = -1, defaultInterval_ = -1;  // MinUpdateInterval now, and Windows' own (100 ns)
  HWND hwnd_ = nullptr;
  int adapter_ = -1;
  bool paused_ = false;
  bool measureDirty_ = false;
  uint64_t dirtyArea_ = 0, frameArea_ = 0;
  ICaptureFrame* kept_ = nullptr;  // V-4: the newest frame, not copied yet
  FrameSignal* signal_ = nullptr;
  EventRegistrationToken token_{};
  bool signaled_ = false;
  unsigned signals_ = 0;           // FrameArrived's messages taken
  ID3D11Texture2D* texture_ = nullptr;
  UINT texW_ = 0, texH_ = 0;
  SizeInt32 size_{};
  unsigned frames_ = 0;
  unsigned arrived_ = 0;
};

// ---- V-2: SteamVR -----------------------------------------------------------
// What openvr_api.dll does (openvr/src/openvr_api_public.cpp): the runtime's
// folder from %LOCALAPPDATA%\openvr\openvrpaths.vrpath, then
// <runtime>\bin\vrclient_x64.dll's VRClientCoreFactory.
class IVRClientCore {  // openvr/src/ivrclientcore.h
 public:
  virtual vr::EVRInitError Init(vr::EVRApplicationType type, const char* startupInfo) = 0;
  virtual void Cleanup() = 0;
  virtual vr::EVRInitError IsInterfaceVersionValid(const char* version) = 0;
  virtual void* GetGenericInterface(const char* version, vr::EVRInitError* error) = 0;
  virtual bool BIsHmdPresent() = 0;
  virtual const char* GetEnglishStringForHmdError(vr::EVRInitError error) = 0;
  virtual const char* GetIDForVRInitError(vr::EVRInitError error) = 0;
};
const char kClientCoreVersion[] = "IVRClientCore_003";

std::wstring Utf8ToWide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

// The first entry of "runtime": [ "..." ] in openvrpaths.vrpath (JSON).
std::wstring RuntimePath() {
  std::wstring file;
  wchar_t env[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"VR_PATHREG_OVERRIDE", env, MAX_PATH);
  if (n && n < MAX_PATH) {
    file = env;
  } else {
    wchar_t local[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local))) return L"";
    file = std::wstring(local) + L"\\openvr\\openvrpaths.vrpath";
  }
  HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return L"";
  std::string json;
  char buf[4096];
  DWORD got = 0;
  while (json.size() < (1u << 20) && ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) json.append(buf, got);
  CloseHandle(h);
  size_t p = json.find("\"runtime\"");
  if (p == std::string::npos || (p = json.find('[', p)) == std::string::npos) return L"";
  p = json.find_first_not_of(" \t\r\n", p + 1);
  if (p == std::string::npos || json[p] != '"') return L"";
  std::string path;
  for (++p; p < json.size() && json[p] != '"'; ++p) {
    if (json[p] == '\\' && p + 1 < json.size()) {
      char c = json[++p];
      path += c == '/' ? '/' : c == 'n' ? '\n' : c == 't' ? '\t' : c;  // \\ \" \/
    } else {
      path += json[p];
    }
  }
  return Utf8ToWide(path);
}

// The dashboard tab's toolbar, left to right.
enum Tool { kToolFront, kToolHand, kToolSmaller, kToolLarger, kToolBack, kToolSearch, kToolEnd, kToolMenu, kTools };
const wchar_t* const kToolNames[kTools] = {L"目の前へ", nullptr, L"小さく", L"大きく", L"戻る", L"検索", L"VR終了",
                                           L"メニュー"};
// The hand button: where it goes next (room -> left hand -> right hand -> room).
const wchar_t* const kHandNames[3] = {L"左手へ", L"右手へ", L"空間へ"};
// A button's name: the hand button says where it goes; in the Discord window
// "search" is Discord's quick switcher (to a channel, a DM or a server).
const wchar_t* ToolName(int tool) {
  if (tool == kToolHand) return kHandNames[g.cfg.vrAttach];
  if (tool == kToolSearch && g.discord) return L"移動";
  if (tool == kToolEnd && kVrEdition) return L"終了";  // FloatVR is VR only: its end
  return kToolNames[tool];
}
// What SteamVR's keyboard is open for (its user value).
enum : uint64_t { kKeyNone, kKeyNavigate, kKeyEdit };

using Poses = vr::TrackedDevicePose_t[vr::k_unMaxTrackedDeviceCount];

struct Vr {
  HMODULE client = nullptr;
  IVRClientCore* core = nullptr;
  vr::IVRSystem* system = nullptr;
  vr::IVROverlay* overlay = nullptr;
  vr::VROverlayHandle_t handle = vr::k_ulOverlayHandleInvalid;  // in the room, in front of the user
  vr::VROverlayHandle_t dash = vr::k_ulOverlayHandleInvalid;    // the "Float" tab of the dashboard
  vr::VROverlayHandle_t thumb = vr::k_ulOverlayHandleInvalid;   // ... and its icon
  bool dashShown = false;
  WindowCapture capture;
  bool captureOnly = false;  // self-test: the capture without SteamVR
  int alphaOpacity = -1;     // the window opacity the overlay's alpha was set from
  SIZE mouseScale{};         // the page's size in pixels, the overlays' mouse coordinates
  vrpose::Press press;       // the laser's trigger held on the page: a click or a drag (#7)
  ULONGLONG rightTick = 0;   // #8: when a long press sent a right click
  float lastX = 0, lastY = 0;  // where the laser last pointed, in CSS pixels
  vr::VROverlayHandle_t pressOn = vr::k_ulOverlayHandleInvalid;  // where the trigger was last pulled
  vr::TrackedDeviceIndex_t onHand = vr::k_unTrackedDeviceIndexInvalid;  // the controller it is on
  ULONGLONG pressTick = 0;     // ... and when (a text field it focuses gets the keyboard)
  ID3D11Texture2D* dashTex = nullptr;  // the tab's picture: the page, the toolbar under it
  SIZE dashTexSize{};
  LONG dashPageH = 0;          // the page's height in dashTex
  float dashWidth = 0, barHeight = 0;  // in the tab's mouse coordinates (the page's pixels)
  int hover = -1, barDown = -1;  // the toolbar button under the laser / pressed on
  uint64_t keyboard = kKeyNone;
  bool editSingle = true;      // the text field is one line: Enter after the text
  std::wstring keyboardText;   // what the keyboard opened with
  // VR on: shown, or waiting for SteamVR to (re)start. Which vrserver.exe it is on,
  // which one said it is closing (not back onto that one), and a failed one's retry time.
  bool wanted = false;
  DWORD serverPid = 0, quitPid = 0, failedPid = 0;
  ULONGLONG retryAt = 0;
  // V-2: the handle under the window in the room, shown while the dashboard is
  // open (the laser is out). The trigger on it holds the window to the controller.
  vr::VROverlayHandle_t grab = vr::k_ulOverlayHandleInvalid;
  bool dashOpen = false;
  std::wstring grabDrawn;      // the bar's look as last drawn (DrawGrab)
  // #9: Float's menu in VR: under the window's bar (its rows), and in the tab's toolbar (a page of it).
  bool menu = false, dashMenu = false;
  int dashPage = 0;
  ULONGLONG closeArmed = 0;    // "close" pressed once: a second press within 4 s closes
  int barHover = -2, barPress = -2;  // the part of the bar under the laser / pressed on (kBar*)
  float grabX = 0, grabY = 0;  // where the laser is on the handle, in its texture's pixels
  vrpose::Pose room = vrpose::Identity();  // where the window is in the room (standing space)
  vr::TrackedDeviceIndex_t holder = vr::k_unTrackedDeviceIndexInvalid;  // the controller holding it
  vrpose::Pose held = vrpose::Identity();  // ... and the window in that controller's frame
  // V-3c: the laser in the game (the dashboard closed), out while a controller points at the window.
  vr::IVRRenderModels* models = nullptr;  // for the controllers' tips (optional)
  vrpose::Aim aim;
  bool laser = false;          // MakeOverlaysInteractiveIfVisible is set on the window
  ULONGLONG mouseTick = 0;     // SteamVR's laser last moved on the window or the handle (0: it left)
  bool keyboardUp = false;     // SteamVR's keyboard is open for Float
  vr::TrackedDeviceIndex_t aimDev = vr::k_unTrackedDeviceIndexInvalid;  // the controller pointing at it
  vr::TrackedDeviceIndex_t tipDev[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
  vrpose::Pose tip[2] = {vrpose::Identity(), vrpose::Identity()};  // left, right: the tip in the controller
  ULONGLONG tipRetry[2] = {0, 0};  // the tip was not known: ask again then
  // V-4: out of the headset's sight, the window's texture is not updated.
  float viewCone = 0;          // half angle (degrees) of what the headset shows, with a margin; 0: not asked yet
  bool testAway = false;       // self-test: as if out of sight
  // V-3e: on a hand (VrGlance), shown like a watch: while the wrist is turned up and looked at.
  vrpose::Aim glance;
  bool hidden = false;         // the window is hidden for now (the wrist not looked at)
  // #13 P1: the page rests (not drawn) while nobody sees it in VR.
  bool resting = false;        // WebView2 hidden now
  ULONGLONG awayAt = 0;        // out of sight and not in use since then (0: it is not)
  ULONGLONG wokeAt = 0;        // drawn again then, its new picture not copied yet (0: not waking)
  ULONGLONG drawnAt = 0;       // ... float.js said it was drawn then
  ULONGLONG restAt = 0;        // #13 P2: resting since then
  ULONGLONG releaseMs = 60000; // ... this long: the capture's pool let go (shorter in the self-test)
#ifdef FLOAT_SELFTEST
  ULONGLONG testWokeFrom = 0;  // woken then, its first picture not copied yet
  long testWokeMs = -1;        // ... copied this long after
  DWORD testWokePixel = 0;     // ... its middle
  bool testWokeDrawn = false;  // ... after float.js said the page was drawn (else after 1 s)
#endif
  // V-3f: Japanese input. What SteamVR's keyboard gave in romaji, its readings
  // word by word as the IME converts them, then the candidates on the bar.
  uint64_t typedFor = kKeyNone;  // the keyboard it came from (kKeyEdit / kKeyNavigate)
  bool typedSingle = true;     // ... a one-line text field: Enter once picked
  std::wstring typed;          // as typed
  std::vector<std::wstring> words;  // the readings (hiragana), word by word
  std::vector<std::vector<std::wstring>> answers;  // the IME's candidates, for the words asked so far
  ULONGLONG askedAt = 0;
  std::vector<std::wstring> cands;  // on the bar until one is picked (the first is in the field)
  ULONGLONG candsUntil = 0;
  int candsLook = 0;           // changes with the candidates (the bar's look)
  // Lightness: the timer's pace (fast while the laser or the dashboard is on
  // Float), and the poses, asked once a tick.
  UINT tickMs = 0;
  unsigned tick = 0, posesAt = ~0u;
  Poses poses{};
  // D-2 (the Discord window): a notification, under the eyes for a few seconds.
  vr::VROverlayHandle_t toast = vr::k_ulOverlayHandleInvalid;
  ComPtr<ICoreWebView2Notification> toastOf;  // told it was closed (or clicked) when it goes
  ULONGLONG toastUntil = 0;                   // 0: none shown
  bool toastStays = false;                    // not closed when the window is seen (a measurement's result)
  // G-0, #13 P0: what Float costs the game (VrBenchStart). SteamVR's frame
  // timings, and the GPU, memory and CPU use of Float's processes (both
  // windows'), with Float shown, out of sight and hidden in turn.
  vr::IVRCompositor* compositor = nullptr;  // for the timings (optional)
  ULONGLONG benchAt = 0;       // when it started; 0: not measuring
  ULONGLONG benchLeadMs = 0, benchPhaseMs = 0, benchSettleMs = 0;  // its pace (shorter in the self-test)
  int benchPhase = -1;         // 0..5 (kBenchOrder); -1: before the first
  ULONGLONG benchPhaseAt = 0;  // when this phase began
  bool benchSettled = false;   // the phase's first 2 s are over (counted from here)
  ULONGLONG benchSampled = 0;    // the last read of the counters
  ULONGLONG benchFramesRead = 0; // the last read of SteamVR's frame timings
  uint32_t benchFrom = 0;      // frames up to this one are not counted (before the phase settled)
  bool benchOff = false;       // hidden for the measurement: no overlay, the page not drawn
  bool benchAway = false;      // out of sight for the measurement: no copies (V-4), the overlay kept
  bool gpuCounters = false;    // Windows' GPU counters are open
  vrbench::Phase bench[3];     // shown, away, hidden
  uint64_t benchArrived0 = 0, benchCopied0 = 0, benchSent0 = 0;  // the capture's counts when the phase settled ...
  uint64_t benchDirty0 = 0, benchArea0 = 0;                      // ... its frames' changed and whole areas (#13 P2)
  ULONGLONG benchCountAt = 0;                                    // ... then; 0: not counting
  uint64_t benchArrivedStart = 0, benchCopiedStart = 0;  // ... when it began (its first new picture)
  bool benchFirstSeen = false;
  std::vector<vrbench::Proc> benchProcs;  // the processes' last sample in this phase ...
  ULONGLONG benchProcsAt = 0;             // ... taken then; 0: none yet
  std::wstring benchFile;      // the last result's file name
  uint64_t sent = 0;           // textures given to SteamVR
  double copyDueAt = 0;        // G-4: when the next frame may go to SteamVR (ms, NowMs)
  DWORD yieldedGpu = 0;        // G-3: the WebView2 GPU process given a lower GPU priority
  bool yieldedSelf = false;    // ... and this process (its copies of the capture)
  double picture = 1.0;        // G-2: the share of the page's pixels asked of the window
  ULONGLONG pictureAt = 0;     // ... last worked out
} g_vr;

const UINT kVrTimer = 10;
// The dashboard tab: its width (SteamVR scales the dashboard), and about how far
// from the user it is (for the laser's click slop, #7: an estimate).
const double kDashWidthM = 2.0, kDashEyeM = 2.0;
const UINT kVrWatchTimer = 11;  // while VR is on: is SteamVR there, gone, restarted?
const UINT kVrWatchMs = 3000;
// kVrTimer: ~90 Hz while the laser or the dashboard is on Float (its pointer, its
// events), ~20 Hz otherwise (pointing at it, the wrist turned up: noticed within
// 50 ms). The window's frames come by FrameArrived, not by the timer.
const UINT kFastMs = 11, kSlowMs = 50;

// SteamVR's server process: false if the process list could not be read.
bool FindSteamVr(DWORD* pid) {
  *pid = 0;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  for (BOOL ok = Process32FirstW(snap, &pe); ok && !*pid; ok = Process32NextW(snap, &pe))
    if (_wcsicmp(pe.szExeFile, L"vrserver.exe") == 0) *pid = pe.th32ProcessID;
  CloseHandle(snap);
  return true;
}

// What SteamVR's start-up error means for the user, and what to do (#12); its
// own English text and number follow, for a search or a report.
std::wstring InitErrorText(vr::EVRInitError e, const char* why) {
  const wchar_t* text;
  switch (e) {
    case vr::VRInitError_Init_HmdNotFound:
    case vr::VRInitError_Init_HmdNotFoundPresenceFailed:
    case vr::VRInitError_Init_HmdDriverIdIsNone:
    case vr::VRInitError_Driver_HmdUnknown:
    case vr::VRInitError_Driver_HmdDisplayNotFound:
    case vr::VRInitError_Driver_HmdDisplayNotFoundLaptop:
      text = L"ヘッドセットが見つかりません。ヘッドセットをつないでから（Quest は Steam Link か Air Link を始めてから）、"
             L"もう一度選んでください";
      break;
    case vr::VRInitError_Init_InstallationNotFound:
    case vr::VRInitError_Init_InstallationCorrupt:
    case vr::VRInitError_Init_PathRegistryNotFound:
    case vr::VRInitError_Steam_SteamInstallationNotFound:
      text = L"SteamVR が見つからないか、壊れています。Steam で SteamVR をインストールし直してください";
      break;
    case vr::VRInitError_Init_InitCanceledByUser:
      text = L"SteamVR の起動が取り消されました";
      break;
    case vr::VRInitError_Init_AnotherAppLaunching:
    case vr::VRInitError_Init_ShuttingDown:
    case vr::VRInitError_Init_RebootingBusy:
    case vr::VRInitError_Init_FirmwareUpdateBusy:
      text = L"SteamVR が起動・終了・更新の途中です。少し待ってから、もう一度選んでください";
      break;
    case vr::VRInitError_Driver_RuntimeOutOfDate:
      text = L"SteamVR が古いため使えません。Steam で SteamVR を更新してください";
      break;
    case vr::VRInitError_IPC_ServerInitFailed:
    case vr::VRInitError_IPC_ConnectFailed:
    case vr::VRInitError_IPC_CompositorConnectFailed:
    case vr::VRInitError_IPC_CompositorInvalidConnectResponse:
    case vr::VRInitError_IPC_ConnectFailedAfterMultipleAttempts:
    case vr::VRInitError_IPC_ConnectFailedAfterTargetExited:
    case vr::VRInitError_Init_VRServiceStartupFailed:
    case vr::VRInitError_Init_VRMonitorStartupFailed:
    case vr::VRInitError_Init_VRDashboardStartupFailed:
      text = L"SteamVR を起動できませんでした。SteamVR を起動し直してから、もう一度選んでください";
      break;
    default:
      text = L"SteamVR に接続できません";
      break;
  }
  return std::wstring(text) + L"（" + Utf8ToWide(why ? why : "?") + L"、" + std::to_wstring((int)e) + L"）";
}

bool LoadRuntime(std::wstring* error) {
  std::wstring runtime = RuntimePath();
  if (runtime.empty()) return *error = L"SteamVR が見つかりません（openvrpaths.vrpath がありません）", false;
  std::wstring dll = runtime + L"\\bin\\vrclient_x64.dll";
  g_vr.client = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (!g_vr.client) return *error = L"SteamVR を読み込めません: " + dll, false;
  using Factory = void* (*)(const char*, int*);
  auto factory = reinterpret_cast<Factory>(reinterpret_cast<void*>(GetProcAddress(g_vr.client, "VRClientCoreFactory")));
  int rc = 0;
  g_vr.core = factory ? static_cast<IVRClientCore*>(factory(kClientCoreVersion, &rc)) : nullptr;
  if (!g_vr.core) return *error = L"この SteamVR とは接続できません（IVRClientCore）", false;
  vr::EVRInitError e = g_vr.core->Init(vr::VRApplication_Overlay, nullptr);
  if (e != vr::VRInitError_None) {
    const char* why = g_vr.core->GetEnglishStringForHmdError(e);
    *error = InitErrorText(e, why);
    g_vr.core = nullptr;  // Init failed: nothing to clean up
    return false;
  }
  g_vr.system = static_cast<vr::IVRSystem*>(g_vr.core->GetGenericInterface(vr::IVRSystem_Version, &e));
  g_vr.overlay = static_cast<vr::IVROverlay*>(g_vr.core->GetGenericInterface(vr::IVROverlay_Version, &e));
  if (!g_vr.system || !g_vr.overlay) return *error = L"この SteamVR はオーバーレイに対応していません", false;
  g_vr.models = static_cast<vr::IVRRenderModels*>(g_vr.core->GetGenericInterface(vr::IVRRenderModels_Version, &e));
  g_vr.compositor = static_cast<vr::IVRCompositor*>(g_vr.core->GetGenericInterface(vr::IVRCompositor_Version, &e));
  return true;
}

void CloseToast(bool open);
void BenchStop();

void UnloadRuntime() {
  BenchStop();
  CloseToast(false);
  if (g_vr.overlay && g_vr.toast != vr::k_ulOverlayHandleInvalid) g_vr.overlay->DestroyOverlay(g_vr.toast);
  g_vr.toast = vr::k_ulOverlayHandleInvalid;
  if (g_vr.overlay && g_vr.handle != vr::k_ulOverlayHandleInvalid) g_vr.overlay->DestroyOverlay(g_vr.handle);
  if (g_vr.overlay && g_vr.dash != vr::k_ulOverlayHandleInvalid) g_vr.overlay->DestroyOverlay(g_vr.dash);
  if (g_vr.overlay && g_vr.grab != vr::k_ulOverlayHandleInvalid) g_vr.overlay->DestroyOverlay(g_vr.grab);
  g_vr.handle = g_vr.dash = g_vr.thumb = g_vr.grab = vr::k_ulOverlayHandleInvalid;
  g_vr.dashOpen = false;
  g_vr.grabDrawn.clear();
  g_vr.menu = g_vr.dashMenu = false;
  g_vr.dashPage = 0;
  g_vr.closeArmed = 0;
  g_vr.barHover = g_vr.barPress = -2;
  g_vr.holder = vr::k_unTrackedDeviceIndexInvalid;
  g_vr.dashShown = false;
  g_vr.mouseScale = SIZE{};
  g_vr.press.End();
  Release(g_vr.dashTex);
  g_vr.dashTexSize = SIZE{};
  g_vr.hover = g_vr.barDown = -1;
  g_vr.pressOn = vr::k_ulOverlayHandleInvalid;
  g_vr.onHand = vr::k_unTrackedDeviceIndexInvalid;
  g_vr.keyboard = kKeyNone;
  g_vr.models = nullptr;
  g_vr.compositor = nullptr;
  g_vr.aim = vrpose::Aim{};
  g_vr.laser = g_vr.keyboardUp = false;
  g_vr.mouseTick = 0;
  g_vr.aimDev = g_vr.tipDev[0] = g_vr.tipDev[1] = vr::k_unTrackedDeviceIndexInvalid;
  g_vr.viewCone = 0;  // the next headset may differ
  g_vr.glance = vrpose::Aim{};
  g_vr.hidden = false;
  kanji::Cancel();
  g_vr.words.clear();
  g_vr.answers.clear();
  g_vr.cands.clear();
  g_vr.overlay = nullptr;
  g_vr.system = nullptr;
  if (g_vr.core) g_vr.core->Cleanup();
  g_vr.core = nullptr;
  if (g_vr.client) FreeLibrary(g_vr.client);
  g_vr.client = nullptr;
}

// ---- V-2: where the window is in the room ----

static_assert(sizeof(vrpose::Pose) == sizeof(vr::HmdMatrix34_t), "the same 3x4 floats");
vrpose::Pose P(const vr::HmdMatrix34_t& t) {
  vrpose::Pose p;
  std::memcpy(&p, &t, sizeof p);
  return p;
}
vr::HmdMatrix34_t H(const vrpose::Pose& p) {
  vr::HmdMatrix34_t t;
  std::memcpy(&t, &p, sizeof t);
  return t;
}

// A tracked device (0: the headset) now, in standing space.
bool DevicePose(vr::TrackedDeviceIndex_t dev, vrpose::Pose* out) {
  if (dev >= vr::k_unMaxTrackedDeviceCount) return false;
  vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
  g_vr.system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, dev + 1);
  if (!poses[dev].bPoseIsValid) return false;
  *out = P(poses[dev].mDeviceToAbsoluteTracking);
  return true;
}

void PlaceGrab();
void DrawGrab();

void SetRoom(const vrpose::Pose& p) {
  g_vr.room = p;
  vr::HmdMatrix34_t t = H(p);
  g_vr.overlay->SetOverlayTransformAbsolute(g_vr.handle, vr::TrackingUniverseStanding, &t);
  PlaceGrab();
}

// In front of the headset, level, facing it (standing universe).
void PlaceInFront() {
  if (!g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  float d = std::max(0.3f, g.cfg.vrDistance / 100.0f);
  float px = 0, py = 1.5f, pz = 0, fx = 0, fz = -1;  // no pose: 1.5 m up, looking down -Z
  vr::TrackedDevicePose_t pose{};
  g_vr.system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, &pose, 1);
  if (pose.bPoseIsValid) {
    const auto& m = pose.mDeviceToAbsoluteTracking.m;
    px = m[0][3];
    py = m[1][3];
    pz = m[2][3];
    float x = -m[0][2], z = -m[2][2];  // the headset looks down its -Z axis; keep it level
    float len = std::sqrt(x * x + z * z);
    if (len > 1e-3f) {
      fx = x / len;
      fz = z / len;
    }
  }
  // Overlay axes: Z toward the viewer (-forward), Y up, X = Y x Z.
  float zx = -fx, zz = -fz;
  vr::HmdMatrix34_t t{};
  t.m[0][0] = zz;  t.m[0][1] = 0; t.m[0][2] = zx; t.m[0][3] = px + fx * d;
  t.m[1][0] = 0;   t.m[1][1] = 1; t.m[1][2] = 0;  t.m[1][3] = py;
  t.m[2][0] = -zx; t.m[2][1] = 0; t.m[2][2] = zz; t.m[2][3] = pz + fz * d;
  SetRoom(P(t));
}

// On a hand (VrAttach): above the controller, tilted toward the eyes like a
// watch. Controller axes: -Z where it points, +Y up, +Z toward the wrist.
vrpose::Pose HandOffset() {
  const float c = 0.643f, s = 0.766f;  // 50 degrees about X: facing up and back
  return vrpose::Pose{{{1, 0, 0, 0}, {0, c, s, 0.08f}, {0, -s, c, 0.05f}}};
}

bool AttachToHand() {
  vr::TrackedDeviceIndex_t dev = g_vr.system->GetTrackedDeviceIndexForControllerRole(
      g.cfg.vrAttach == 1 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand);
  if (dev == vr::k_unTrackedDeviceIndexInvalid) return false;
  vr::HmdMatrix34_t t = H(HandOffset());
  if (g_vr.overlay->SetOverlayTransformTrackedDeviceRelative(g_vr.handle, dev, &t) != vr::VROverlayError_None)
    return false;
  g_vr.onHand = dev;
  return true;
}

// Where VrAttach says; in the room where it was last put (VrPlace), else in
// front. In front while that hand's controller is not there (it moves to the
// hand when the controller connects).
void Place() {
  if (!g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  if (g_vr.holder != vr::k_unTrackedDeviceIndexInvalid) {  // one held is let go
    g_vr.holder = vr::k_unTrackedDeviceIndexInvalid;
  }
  if (g.cfg.vrAttach && AttachToHand()) {
    PlaceGrab();  // under it, on the hand
    return;
  }
  g_vr.onHand = vr::k_unTrackedDeviceIndexInvalid;
  vrpose::Pose put;
  if (!g.cfg.vrAttach && vrpose::FromText(g.cfg.vrPlace, &put)) {
    SetRoom(put);
  } else {
    PlaceInFront();
  }
}

int& ActiveWidth() { return g.cfg.vrAttach ? g.cfg.vrHandWidth : g.cfg.vrWidth; }

void ApplyLook() {
  if (!g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  g_vr.overlay->SetOverlayWidthInMeters(g_vr.handle, std::max(0.05f, ActiveWidth() / 100.0f));
  g_vr.overlay->SetOverlayAlpha(g_vr.handle, std::min(1.0f, std::max(0.2f, g.cfg.opacity / 100.0f)));
  g_vr.alphaOpacity = g.cfg.opacity;
  PlaceGrab();  // under the window, whatever its size
}

// The laser can point at an overlay: mouse events in its pixels, and the
// controller's stick as a wheel. Shown opaque whatever the capture's alpha.
void TakeInput(vr::VROverlayHandle_t h) {
  g_vr.overlay->SetOverlayInputMethod(h, vr::VROverlayInputMethod_Mouse);
  g_vr.overlay->SetOverlayFlag(h, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);
  g_vr.overlay->SetOverlayFlag(h, vr::VROverlayFlags_IgnoreTextureAlpha, true);
}

// The dashboard tab's icon: Float's icon on a dark square (RGBA).
void SetThumbnail(vr::VROverlayHandle_t h) {
  const int n = 64;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = n;
  bi.bmiHeader.biHeight = -n;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HICON icon = (HICON)LoadImageW(g.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, n, n, 0);
  if (dc && bmp && bits) {
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT r{0, 0, n, n};
    HBRUSH bg = CreateSolidBrush(RGB(32, 32, 36));
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    if (icon) DrawIconEx(dc, 0, 0, icon, n, n, 0, nullptr, DI_NORMAL);
    GdiFlush();
    std::vector<uint8_t> rgba(n * n * 4);
    const uint8_t* p = static_cast<const uint8_t*>(bits);
    for (int i = 0; i < n * n; ++i) {  // BGRA -> RGBA, opaque
      rgba[i * 4 + 0] = p[i * 4 + 2];
      rgba[i * 4 + 1] = p[i * 4 + 1];
      rgba[i * 4 + 2] = p[i * 4 + 0];
      rgba[i * 4 + 3] = 255;
    }
    g_vr.overlay->SetOverlayRaw(h, rgba.data(), n, n, 4);
    SelectObject(dc, old);
  }
  if (icon) DestroyIcon(icon);
  if (bmp) DeleteObject(bmp);
  if (dc) DeleteDC(dc);
}

// CSS pixels per pixel of the page's picture.
double CssPerPixel() {
  double scale = g.dpi / 96.0, zoom = 1.0;
  if (g.ctrl) {
    g.ctrl->get_ZoomFactor(&zoom);
    if (auto c3 = g.ctrl.As<ICoreWebView2Controller3>()) c3->get_RasterizationScale(&scale);
  }
  return scale * zoom > 0 ? 1.0 / (scale * zoom) : 1.0;
}

void Cdp(const wchar_t* method, const wchar_t* json) {
  if (!g.wv) return;
  static ComPtr<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler> ignore =
      Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([](HRESULT, LPCWSTR) { return S_OK; });
  g.wv->CallDevToolsProtocolMethod(method, json, ignore.Get());
}

// Where the laser points, from the overlay's mouse coordinates (the page's
// pixels, GL style: 0,0 at the bottom left) to the page's CSS pixels.
void PointAt(float x, float y) {
  RECT c = WebViewRect();
  double css = CssPerPixel();
  g_vr.lastX = (float)(x * css);
  g_vr.lastY = (float)((c.bottom - c.top - y) * css);
}

// A button of the mouse pressed or let go at x,y (CSS px) on the page.
void MouseButton(bool down, int x, int y, bool right = false) {
  wchar_t json[192];
  wsprintfW(json, L"{\"type\":\"%s\",\"x\":%d,\"y\":%d,\"button\":\"%s\",\"buttons\":%d,\"clickCount\":1}",
            down ? L"mousePressed" : L"mouseReleased", x, y, right ? L"right" : L"left", down ? (right ? 2 : 1) : 0);
  Cdp(L"Input.dispatchMouseEvent", json);
}

double WindowDistance();

// #7: how far the laser may wander from where the trigger was pulled, in CSS px,
// and the press still be a click (vrpose::ClickSlop), on the overlay pulled on.
double ClickSlop() {
  RECT c = WebViewRect();
  double page = (c.right - c.left) * CssPerPixel();
  if (g_vr.pressOn != vr::k_ulOverlayHandleInvalid && g_vr.pressOn == g_vr.dash)
    return vrpose::ClickSlop(kDashWidthM, kDashEyeM, page);
  return vrpose::ClickSlop(std::max(0.05, ActiveWidth() / 100.0), WindowDistance(), page);
}

// #13 P1: the page shown again after resting has been drawn for 50 ms (float.js
// "vdrawn"), or 1 s has gone by: its newest picture is the page, not the empty
// window captured while it was hidden. Then waking is over.
bool WokenUp() {
  if (!g_vr.wokeAt) return true;
  ULONGLONG now = GetTickCount64();
  if ((g_vr.drawnAt && now - g_vr.drawnAt >= 50) || now - g_vr.wokeAt >= 1000) {
#ifdef FLOAT_SELFTEST
    g_vr.testWokeDrawn = g_vr.drawnAt != 0;
#endif
    g_vr.wokeAt = g_vr.drawnAt = 0;
    return true;
  }
  return false;
}

// The picture in VR is older than the page (it rests, or is waking): the
// trigger does not click on it, as what it shows may have moved.
bool PictureStale() { return g_vr.resting || !WokenUp(); }

// A laser event on an overlay -> the page, at the point PointAt last set. With
// the trigger held, the page gets the press once it is a click (let go) or a
// drag (moved past the slop): a shaking hand does not drag or select (#7).
bool Pointer(uint32_t type, uint32_t button, float scrollY) {
  if (!g.wv) return false;
  int px = (int)std::lround(g_vr.lastX), py = (int)std::lround(g_vr.lastY);
  wchar_t json[192];
  vrpose::Press& p = g_vr.press;
  switch (type) {
    case vr::VREvent_MouseMove: {
      vrpose::Press::Step step = p.Moved(g_vr.lastX, g_vr.lastY, GetTickCount64());
      if (step == vrpose::Press::kStill) return true;  // still a click
      if (step == vrpose::Press::kDragStarts) MouseButton(true, (int)std::lround(p.x), (int)std::lround(p.y));
      wsprintfW(json, L"{\"type\":\"mouseMoved\",\"x\":%d,\"y\":%d,\"button\":\"%s\",\"buttons\":%d}", px, py,
                p.Dragging() ? L"left" : L"none", p.Dragging() ? 1 : 0);
      break;
    }
    case vr::VREvent_MouseButtonDown:
      if (button != vr::VRMouseButton_Left) return false;  // the trigger; other buttons stay with SteamVR
      if (PictureStale()) return false;  // #13 P1: dropped (its release too: nothing is down)
      g_vr.pressTick = GetTickCount64();
      p.Start(g_vr.lastX, g_vr.lastY, g_vr.pressTick, ClickSlop());
      return true;
    case vr::VREvent_MouseButtonUp:
      if (button != vr::VRMouseButton_Left) return false;
      if (!p.down) return true;
      if (p.held) {  // a long press: its right click was sent
      } else if (p.drag) {
        MouseButton(false, px, py);
      } else {  // a click, where the trigger was pulled
        int x = (int)std::lround(p.x), y = (int)std::lround(p.y);
        MouseButton(true, x, y);
        MouseButton(false, x, y);
      }
      p.End();
      return true;
    case vr::VREvent_ScrollDiscrete:  // one step of the stick = one notch of a wheel (100 CSS px)
      wsprintfW(json, L"{\"type\":\"mouseWheel\",\"x\":%d,\"y\":%d,\"deltaX\":0,\"deltaY\":%d}", px, py,
                (int)std::lround(-scrollY * 100));
      break;
    default:
      return false;
  }
  Cdp(L"Input.dispatchMouseEvent", json);
  return true;
}

// The laser left the page with the trigger held (or went away): a drag is let
// go where it last was; a press not yet a click or a drag is dropped.
void PointerLetGo() {
  if (g_vr.press.Dragging()) Pointer(vr::VREvent_MouseButtonUp, vr::VRMouseButton_Left, 0);
  g_vr.press.End();
}

// #8: the trigger held still: a right click where it was pulled (the page's
// own menu, e.g. Discord's). The laser has no other button for it.
void LongPress() {
  if (!g.wv || !g_vr.press.Long(GetTickCount64())) return;
  int x = (int)std::lround(g_vr.press.x), y = (int)std::lround(g_vr.press.y);
  g_vr.rightTick = GetTickCount64();
  MouseButton(true, x, y, true);
  MouseButton(false, x, y, true);
}

// ---- V-2 / V-3d: the bar under the window ----

// Out with the laser (the dashboard, or in the game while it points at Float),
// in the room and on a hand: the handle that moves the window, then buttons.
const int kBarW = 1024, kBarH = 64, kBarGrabW = 384;  // its picture (a row); the handle's part
const int kBarTools[] = {kToolFront, kToolHand, kToolBack, kToolSearch, kToolMenu};
const int kBarButtons = sizeof(kBarTools) / sizeof(kBarTools[0]);
// The bar's parts: none, the handle, a button 0..kBarButtons-1, an item of the menu kBarMenu + i.
enum : int { kBarNone = -2, kBarGrab = -1, kBarMenu = 100 };

const int kMaxCands = 5;

// ---- #9: Float's menu in VR ----
// What the PC's menu has that VR needs, for the window's bar (rows under it)
// and the tab's toolbar (a page of it at a time). A command goes to the
// window (WM_APP_CMD) as from the PC's menu, but the opacity (F-E4: only the
// overlay's in FloatVR) and "close" (twice: a slip of the laser does not end it).
enum : int { kMenuFainter = -1, kMenuDeeper = -2, kMenuClose = -3 };
struct MenuItem {
  int id;               // IDM_*, or kMenu*
  std::wstring name;
  bool enabled = true;
  bool keep = false;    // the menu stays open after it (pressed again and again)
};
const int kMenuCols = 4;

std::vector<MenuItem> MenuItems() {
  BOOL fwd = FALSE;
  if (g.wv) g.wv->get_CanGoForward(&fwd);
  std::vector<MenuItem> m;
  m.push_back({IDM_FORWARD, L"進む", fwd != FALSE});
  m.push_back({IDM_RELOAD, L"再読み込み"});
  m.push_back({IDM_HOME, L"ホーム"});
  m.push_back({IDM_MUTE, g.muted ? L"ミュート解除" : L"ミュート"});
  std::wstring now = L"（" + std::to_wstring(g.cfg.opacity) + L"%）";
  m.push_back({kMenuFainter, L"薄く" + now, g.cfg.opacity > 20, true});
  m.push_back({kMenuDeeper, L"濃く" + now, g.cfg.opacity < 100, true});
  if (!g.discord) m.push_back({IDM_FIT, g.fit ? L"フィット解除" : L"動画フィット"});
  if (ParseYouTube(g.url, nullptr))
    m.push_back({IDM_YT_SWITCH, IsPlayerUrl(g.url) ? L"視聴ページで開く" : L"プレイヤーで開く"});
  m.push_back({IDM_DISCORD, g.discord ? L"動画の窓を開く" : L"Discord を開く"});
  m.push_back({IDM_VR_BENCH, VrBenching() ? L"計測中…" : L"負荷を計測", !VrBenching()});
  bool armed = g_vr.closeArmed && GetTickCount64() - g_vr.closeArmed < 4000;
  m.push_back({kMenuClose, armed ? L"もう一度で閉じる" : kVrEdition ? L"終了" : L"閉じる", true, true});
  return m;
}

// An item used: false if it was not (greyed). The menu closes after it unless it keeps it.
bool UseMenuItem(const MenuItem& it) {
  if (!it.enabled) return false;
  switch (it.id) {
    case kMenuFainter:
    case kMenuDeeper: {
      int d = it.id == kMenuDeeper ? 10 : -10;
      if (kVrEdition) g.cfg.opacity = std::max(20, std::min(100, g.cfg.opacity + d));  // the overlay's (ApplyLook)
      else SetOpacity(g.cfg.opacity + d);  // the window's, the overlay with it
      break;
    }
    case kMenuClose: {
      ULONGLONG now = GetTickCount64();
      if (g_vr.closeArmed && now - g_vr.closeArmed < 4000) {
        g_vr.closeArmed = 0;
        PostMessageW(g.hwnd, WM_APP_CMD, IDM_EXIT, 0);
      } else {
        g_vr.closeArmed = now;
      }
      break;
    }
    default:
      PostMessageW(g.hwnd, WM_APP_CMD, (WPARAM)it.id, 0);  // not from inside the timer
      break;
  }
  return true;
}

// The menu's rows under the bar (none while the Japanese candidates are on it).
int MenuRows() {
  if (!g_vr.menu || !g_vr.cands.empty()) return 0;
  return ((int)MenuItems().size() + kMenuCols - 1) / kMenuCols;
}
int BarH() { return kBarH * (1 + MenuRows()); }

// The bar's buttons: its tools, or the Japanese candidates while they are out.
int BarSlots() { return g_vr.cands.empty() ? kBarButtons : (int)std::min<size_t>(g_vr.cands.size(), kMaxCands); }

// The part of the bar at x,y (its picture's pixels; the mouse's y, 0 at the bottom).
int BarPart(float x, float y) {
  int row = (int)((BarH() - y) / kBarH);
  if (row <= 0) {
    if (x < kBarGrabW) return kBarGrab;
    int n = BarSlots();
    return std::min(n - 1, std::max(0, (int)((x - kBarGrabW) * n / (kBarW - kBarGrabW))));
  }
  int i = (row - 1) * kMenuCols + std::min(kMenuCols - 1, std::max(0, (int)(x * kMenuCols / kBarW)));
  return i < (int)MenuItems().size() ? kBarMenu + i : kBarNone;
}

// Out: with the laser (in the game or the dashboard) or Japanese candidates to pick; not with a hidden window.
bool BarShown() { return !g_vr.hidden && (g_vr.dashOpen || g_vr.laser || !g_vr.cands.empty()); }

void UseTool(int i);
void PickCandidate(int i);
void ClearCandidates();
void DrawBar();
void SetDashTexture();

// Drawn with GDI, sent as raw pixels, only when its look changes: the handle
// (held / under the laser), the button under the laser, the hand button's name.
// The user's UI font (it has their language's glyphs), smoothed.
HFONT UiFont(int px, int weight) {
  NONCLIENTMETRICSW nm{};
  nm.cbSize = sizeof(nm);
  SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(nm), &nm, 0);
  LOGFONTW lf = nm.lfMessageFont;
  lf.lfWeight = weight;
  lf.lfQuality = ANTIALIASED_QUALITY;
  lf.lfHeight = -px;
  return CreateFontIndirectW(&lf);
}

// A GDI picture (32-bit, top-down) for SetOverlayRaw: BGRA -> RGBA, and what
// was not drawn on (still 0) clear.
std::vector<uint8_t> Rgba(const void* bits, int w, int h) {
  std::vector<uint8_t> rgba((size_t)w * h * 4);
  const uint8_t* q = static_cast<const uint8_t*>(bits);
  for (int i = 0; i < w * h; ++i) {
    rgba[i * 4 + 0] = q[i * 4 + 2];
    rgba[i * 4 + 1] = q[i * 4 + 1];
    rgba[i * 4 + 2] = q[i * 4 + 0];
    rgba[i * 4 + 3] = (q[i * 4] | q[i * 4 + 1] | q[i * 4 + 2]) ? 255 : 0;
  }
  return rgba;
}

void DrawGrab() {
  if (g_vr.grab == vr::k_ulOverlayHandleInvalid) return;
  bool held = g_vr.holder != vr::k_unTrackedDeviceIndexInvalid;
  bool onHand = g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid;
  std::vector<MenuItem> items;
  if (MenuRows()) items = MenuItems();
  std::wstring look = std::to_wstring((held ? 1 : 0) | (onHand ? 2 : 0) | (g.cfg.vrAttach << 2) |
                                      (g_vr.menu ? 16 : 0)) +
                      L"|" + std::to_wstring(g_vr.barHover) + L"|" + std::to_wstring(g_vr.candsLook);
  for (const MenuItem& it : items) look += L"|" + it.name + (it.enabled ? L"" : L"-");
  if (look == g_vr.grabDrawn) return;
  g_vr.grabDrawn = look;
  const int barH = kBarH * (1 + ((int)items.size() + kMenuCols - 1) / kMenuCols);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = kBarW;
  bi.bmiHeader.biHeight = -barH;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (dc && bmp && bits) {
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    std::memset(bits, 0, (size_t)kBarW * barH * 4);
    HFONT big = UiFont(26, FW_SEMIBOLD), little = UiFont(18, FW_NORMAL);
    HGDIOBJ oldFont = SelectObject(dc, big);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(236, 236, 242));
    auto shape = [&](RECT r, COLORREF c) {
      HBRUSH b = CreateSolidBrush(c);
      HGDIOBJ old = SelectObject(dc, b);
      RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, kBarH, kBarH);
      SelectObject(dc, old);
      DeleteObject(b);
    };
    const UINT one = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
    // The handle.
    RECT h{0, 0, kBarGrabW - 8, kBarH};
    shape(h, held ? RGB(56, 104, 196) : g_vr.barHover == kBarGrab ? RGB(76, 76, 96) : RGB(40, 40, 48));
    if (held) {
      DrawTextW(dc, L"スティック：近く／遠く", -1, &h, one);
    } else {
      RECT top{h.left, 4, h.right, kBarH * 3 / 5}, bottom{h.left, kBarH * 3 / 5 - 4, h.right, kBarH - 4};
      DrawTextW(dc, onHand ? L"つかんで外す" : L"つかんで移動", -1, &top, one);
      SelectObject(dc, little);
      DrawTextW(dc, L"スティック：大きさ", -1, &bottom, one);
      SelectObject(dc, big);
    }
    // The buttons, or the candidates (the first, already in the field, marked); a long one in the small font.
    int n = BarSlots();
    for (int i = 0; i < n; ++i) {
      RECT r{kBarGrabW + (kBarW - kBarGrabW) * i / n + 4, 4, kBarGrabW + (kBarW - kBarGrabW) * (i + 1) / n - 4, kBarH - 4};
      bool cand = !g_vr.cands.empty();
      bool open = !cand && kBarTools[i] == kToolMenu && g_vr.menu;  // the menu's button while it is open
      shape(r, i == g_vr.barHover ? RGB(76, 76, 96) : (cand && i == 0) || open ? RGB(44, 72, 120) : RGB(40, 40, 48));
      std::wstring name = cand ? g_vr.cands[i] : ToolName(kBarTools[i]);
      SIZE ext{};
      GetTextExtentPoint32W(dc, name.c_str(), (int)name.size(), &ext);
      bool tight = ext.cx > r.right - r.left - 8;
      if (tight) SelectObject(dc, little);
      DrawTextW(dc, name.c_str(), (int)name.size(), &r, one | DT_END_ELLIPSIS);
      if (tight) SelectObject(dc, big);
    }
    // #9: the menu's items, kMenuCols to a row under it; a greyed one dim.
    for (size_t i = 0; i < items.size(); ++i) {
      int col = (int)i % kMenuCols, row = 1 + (int)i / kMenuCols;
      RECT r{kBarW * col / kMenuCols + 4, row * kBarH + 4, kBarW * (col + 1) / kMenuCols - 4, (row + 1) * kBarH - 4};
      shape(r, kBarMenu + (int)i == g_vr.barHover && items[i].enabled ? RGB(76, 76, 96) : RGB(40, 40, 48));
      SetTextColor(dc, items[i].enabled ? RGB(236, 236, 242) : RGB(120, 120, 128));
      const std::wstring& name = items[i].name;
      SIZE ext{};
      GetTextExtentPoint32W(dc, name.c_str(), (int)name.size(), &ext);
      bool tight = ext.cx > r.right - r.left - 8;
      if (tight) SelectObject(dc, little);
      DrawTextW(dc, name.c_str(), (int)name.size(), &r, one | DT_END_ELLIPSIS);
      if (tight) SelectObject(dc, big);
    }
    SetTextColor(dc, RGB(236, 236, 242));
    GdiFlush();
    std::vector<uint8_t> rgba = Rgba(bits, kBarW, barH);  // outside the shapes: clear
    g_vr.overlay->SetOverlayRaw(g_vr.grab, rgba.data(), kBarW, barH, 4);
    vr::HmdVector2_t scale{{(float)kBarW, (float)barH}};  // its mouse: the picture's pixels
    g_vr.overlay->SetOverlayMouseScale(g_vr.grab, &scale);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldFont);
    if (big) DeleteObject(big);
    if (little) DeleteObject(little);
    SelectObject(dc, oldBmp);
  }
  if (bmp) DeleteObject(bmp);
  if (dc) DeleteDC(dc);
}

// The bar in the window's frame: centred just under it, as wide as the window
// (36 cm to 1.2 m, so its buttons can be pointed at on a hand too).
vrpose::Pose GrabUnder(float* width) {
  RECT c = WebViewRect();
  float w = std::max(0.05f, ActiveWidth() / 100.0f);
  float aspect = c.right > c.left && c.bottom > c.top ? (float)(c.bottom - c.top) / (c.right - c.left) : 0.5625f;
  float bw = std::min(1.2f, std::max(0.36f, w)), bh = bw * BarH() / kBarW;  // the menu's rows hang down
  *width = bw;
  return vrpose::At(0, -(w * aspect / 2 + 0.015f + bh / 2), 0);
}

// Shown while the laser is out; it goes where the window goes (room, hand, held).
void PlaceGrab() {
  if (!g_vr.overlay || g_vr.grab == vr::k_ulOverlayHandleInvalid) return;
  if (!BarShown()) {
    g_vr.menu = false;  // #9: out of sight, closed
    g_vr.overlay->HideOverlay(g_vr.grab);
    return;
  }
  float bw = 0;
  vrpose::Pose under = GrabUnder(&bw);
  g_vr.overlay->SetOverlayWidthInMeters(g_vr.grab, bw);
  if (g_vr.holder != vr::k_unTrackedDeviceIndexInvalid) {
    vr::HmdMatrix34_t t = H(vrpose::Mul(g_vr.held, under));
    g_vr.overlay->SetOverlayTransformTrackedDeviceRelative(g_vr.grab, g_vr.holder, &t);
  } else if (g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid) {
    vr::HmdMatrix34_t t = H(vrpose::Mul(HandOffset(), under));
    g_vr.overlay->SetOverlayTransformTrackedDeviceRelative(g_vr.grab, g_vr.onHand, &t);
  } else {
    vr::HmdMatrix34_t t = H(vrpose::Mul(g_vr.room, under));
    g_vr.overlay->SetOverlayTransformAbsolute(g_vr.grab, vr::TrackingUniverseStanding, &t);
  }
  DrawGrab();
  g_vr.overlay->ShowOverlay(g_vr.grab);
}

// #9: the menu's rows under the bar, open or closed (the bar's picture and its place).
void SetMenu(bool open) {
  if (open == g_vr.menu) return;
  g_vr.menu = open;
  g_vr.closeArmed = 0;
  PlaceGrab();
}

// Held: the window rides on the controller (SteamVR moves it with no lag).
void SetHeld() {
  vr::HmdMatrix34_t t = H(g_vr.held);
  g_vr.overlay->SetOverlayTransformTrackedDeviceRelative(g_vr.handle, g_vr.holder, &t);
  PlaceGrab();
}

// The trigger on the handle: the controller with the laser takes the window as
// it is. On a hand, it comes off into the room, as big as it was there.
void Hold(vr::TrackedDeviceIndex_t fromEvent) {
  vr::TrackedDeviceIndex_t dev = g_vr.overlay->GetPrimaryDashboardDevice();
  if (dev >= vr::k_unMaxTrackedDeviceCount) dev = fromEvent;
  if (dev >= vr::k_unMaxTrackedDeviceCount) dev = g_vr.aimDev;  // in the game: the one pointing
  vrpose::Pose at;
  if (!DevicePose(dev, &at)) return;
  if (g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid) {
    vrpose::Pose hand;
    if (!DevicePose(g_vr.onHand, &hand)) return;
    g_vr.room = vrpose::Mul(hand, HandOffset());
    g.cfg.vrWidth = std::min(400, std::max(20, g.cfg.vrHandWidth));
    g.cfg.vrAttach = 0;
    g_vr.onHand = vr::k_unTrackedDeviceIndexInvalid;
    ApplyLook();
    DrawBar();  // the tab's hand button: its name
    SetDashTexture();
  }
  g_vr.holder = dev;
  g_vr.held = vrpose::Mul(vrpose::Inverse(at), g_vr.room);
  SetHeld();
}

// Let go: it stays where it is, turned to face the head (level), and is saved.
void LetGo() {
  if (g_vr.holder == vr::k_unTrackedDeviceIndexInvalid) return;
  vrpose::Pose at, head, p = g_vr.room;  // the controller lost: back where it was
  if (DevicePose(g_vr.holder, &at)) p = vrpose::Mul(at, g_vr.held);
  if (DevicePose(vr::k_unTrackedDeviceIndex_Hmd, &head)) p = vrpose::Facing(p, head.m[0][3], head.m[1][3], head.m[2][3]);
  g_vr.holder = vr::k_unTrackedDeviceIndexInvalid;
  SetRoom(p);
  g.cfg.vrPlace = vrpose::ToText(p);
}

void GrabEvents() {
  if (g_vr.grab == vr::k_ulOverlayHandleInvalid) return;
  vr::VREvent_t e;
  while (g_vr.overlay && g_vr.overlay->PollNextOverlayEvent(g_vr.grab, &e, sizeof(e))) {
    bool held = g_vr.holder != vr::k_unTrackedDeviceIndexInvalid;
    switch (e.eventType) {
      case vr::VREvent_MouseMove:
        g_vr.mouseTick = GetTickCount64();
        g_vr.grabX = e.data.mouse.x;
        g_vr.grabY = e.data.mouse.y;
        g_vr.barHover = held ? kBarGrab : BarPart(e.data.mouse.x, e.data.mouse.y);
        DrawGrab();
        break;
      case vr::VREvent_MouseButtonDown: {
        if (e.data.mouse.button != vr::VRMouseButton_Left || held) break;
        g_vr.grabX = e.data.mouse.x;
        g_vr.grabY = e.data.mouse.y;
        int part = BarPart(e.data.mouse.x, e.data.mouse.y);
        if (part == kBarGrab) {
          if (g_vr.menu) SetMenu(false);  // the window moves, the menu goes
          Hold(e.trackedDeviceIndex);
        } else {
          g_vr.barPress = part;  // a button acts when the trigger is let go on it
        }
        break;
      }
      case vr::VREvent_MouseButtonUp:
        if (e.data.mouse.button != vr::VRMouseButton_Left) break;
        if (held) {
          LetGo();
        } else if (g_vr.barPress >= 0 && BarPart(e.data.mouse.x, e.data.mouse.y) == g_vr.barPress) {
          g_vr.pressOn = g_vr.handle;  // the keyboard (search) by the window
          if (g_vr.barPress >= kBarMenu) {
            std::vector<MenuItem> items = MenuItems();
            size_t i = (size_t)(g_vr.barPress - kBarMenu);
            if (i < items.size() && UseMenuItem(items[i]) && !items[i].keep) SetMenu(false);
            else DrawGrab();  // its name (the opacity, "close" once more)
          } else if (!g_vr.cands.empty()) {
            PickCandidate(g_vr.barPress);
          } else {
            UseTool(kBarTools[g_vr.barPress]);
          }
        }
        g_vr.barPress = kBarNone;
        break;
      case vr::VREvent_MouseLeave:  // held, the laser stays on it; if not, let go where it is
        g_vr.mouseTick = 0;
        g_vr.barHover = g_vr.barPress = kBarNone;
        LetGo();
        DrawGrab();
        break;
      case vr::VREvent_ScrollDiscrete: {
        float steps = e.data.scroll.ydelta;  // > 0: the stick pushed forward
        if (held) {
          // Farther / nearer: scaled from the controller about the point the laser
          // holds, so the laser stays on the handle.
          float bw = 0;
          vrpose::Pose under = GrabUnder(&bw);
          float bh = bw * BarH() / kBarW;
          vrpose::Pose spot = vrpose::Mul(vrpose::Mul(g_vr.held, under),
                                          vrpose::At((g_vr.grabX / kBarW - 0.5f) * bw, (g_vr.grabY / BarH() - 0.5f) * bh, 0));
          vrpose::Pose moved = spot;
          vrpose::Reach(&moved, std::pow(1.15f, steps), 0.3f, 10.0f);
          for (int i = 0; i < 3; ++i) g_vr.held.m[i][3] += moved.m[i][3] - spot.m[i][3];
          SetHeld();
        } else {  // larger / smaller, where it is (room or hand)
          int& w = ActiveWidth();
          int lo = g.cfg.vrAttach ? 5 : 20, hi = g.cfg.vrAttach ? 100 : 400;
          w = std::min(hi, std::max(lo, (int)std::lround(w * std::pow(1.1f, steps))));
          ApplyLook();
        }
        break;
      }
    }
  }
}

// ---- V-3c: the laser in the game ----

// SteamVR's laser out for Float with the dashboard closed (the game gets no
// controller input meanwhile), or back in.
void SetLaser(bool on) {
  if (on == g_vr.laser || !g_vr.overlay) return;
  g_vr.laser = on;
  g_vr.overlay->SetOverlayFlag(g_vr.handle, vr::VROverlayFlags_MakeOverlaysInteractiveIfVisible, on);
  if (!on) {
    g_vr.mouseTick = 0;
    if (!g_vr.dashOpen) {  // in the game: a drag ends, a held window is let go
      PointerLetGo();
      LetGo();
    }
  }
  PlaceGrab();  // the handle: out with the laser
}

// The dashboard (and with it the laser) opened or closed.
void DashboardOpen(bool open) {
  g_vr.dashOpen = open;
  if (open) SetLaser(false);  // the dashboard's own laser
  if (!open) {
    LetGo();
    g_vr.dashMenu = false;  // #9: the tab's menu, closed with it
    g_vr.dashPage = 0;
  }
  PlaceGrab();
}

// A controller's tip in its own frame, where SteamVR's laser starts (its render
// model's "tip"); false if that is not known (yet).
bool TipOf(vr::TrackedDeviceIndex_t dev, vrpose::Pose* out) {
  char model[256] = "";
  vr::ETrackedPropertyError pe = vr::TrackedProp_Success;
  vr::VRControllerState_t cs{};
  vr::RenderModel_ControllerMode_State_t ms{};
  vr::RenderModel_ComponentState_t st{};
  if (!g_vr.models ||
      !g_vr.system->GetStringTrackedDeviceProperty(dev, vr::Prop_RenderModelName_String, model, sizeof model, &pe) ||
      !model[0] || !g_vr.models->GetComponentState(model, vr::k_pch_Controller_Component_Tip, &cs, &ms, &st))
    return false;
  *out = P(st.mTrackingToComponentLocal);
  return true;
}

// All tracked devices now, in standing space: asked once a tick (or a frame).
const Poses& AllPoses() {
  if (g_vr.posesAt != g_vr.tick) {
    g_vr.system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, g_vr.poses,
                                                 vr::k_unMaxTrackedDeviceCount);
    g_vr.posesAt = g_vr.tick;
  }
  return g_vr.poses;
}

bool PoseOf(const Poses& poses, vr::TrackedDeviceIndex_t d, vrpose::Pose* p) {
  if (d >= vr::k_unMaxTrackedDeviceCount || !poses[d].bPoseIsValid) return false;
  *p = P(poses[d].mDeviceToAbsoluteTracking);
  return true;
}

// Where the window is now (held, on a hand or in the room) and its size in
// metres. False if the controller it is on or in is not tracked.
bool WindowNow(const Poses& poses, vrpose::Pose* win, float* w, float* h) {
  vrpose::Pose dev;
  *win = g_vr.room;
  if (g_vr.holder != vr::k_unTrackedDeviceIndexInvalid) {
    if (!PoseOf(poses, g_vr.holder, &dev)) return false;
    *win = vrpose::Mul(dev, g_vr.held);
  } else if (g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid) {
    if (!PoseOf(poses, g_vr.onHand, &dev)) return false;
    *win = vrpose::Mul(dev, HandOffset());
  }
  RECT c = WebViewRect();
  *w = std::max(0.05f, ActiveWidth() / 100.0f);
  *h = c.right > c.left && c.bottom > c.top ? *w * (c.bottom - c.top) / (c.right - c.left) : *w * 0.5625f;
  return true;
}

const double kHandEyeM = 0.4;

// How far the window is from the head: on a hand, about where a watch is
// looked at; in the room, as it is now (VrDistance without a headset).
double WindowDistance() {
  if (g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid) return kHandEyeM;
  double d = g.cfg.vrDistance / 100.0;
  if (!g_vr.system) return d;
  const Poses& poses = AllPoses();
  vrpose::Pose head, win;
  float w = 0, h = 0;
  if (PoseOf(poses, vr::k_unTrackedDeviceIndex_Hmd, &head) && WindowNow(poses, &win, &w, &h)) {
    double x = win.m[0][3] - head.m[0][3], y = win.m[1][3] - head.m[1][3], z = win.m[2][3] - head.m[2][3];
    d = std::sqrt(x * x + y * y + z * z);
  }
  return d;
}

// A controller points at the window (or at its handle, while that is out): the
// ray from its tip meets it within margin metres. Not the hand the window is on.
bool PointedAt(float margin) {
  const Poses& poses = AllPoses();
  auto at = [&](vr::TrackedDeviceIndex_t d, vrpose::Pose* p) { return PoseOf(poses, d, p); };
  vrpose::Pose win;
  float w, h;
  if (!WindowNow(poses, &win, &w, &h)) return false;
  bool handle = BarShown() && g_vr.grab != vr::k_ulOverlayHandleInvalid;  // the bar, while it is out
  float bw = 0;
  vrpose::Pose grab = handle ? vrpose::Mul(win, GrabUnder(&bw)) : win;
  ULONGLONG now = GetTickCount64();
  for (int i = 0; i < 2; ++i) {
    vr::TrackedDeviceIndex_t d = g_vr.system->GetTrackedDeviceIndexForControllerRole(
        i ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand);
    vrpose::Pose p;
    if (d == g_vr.onHand || !at(d, &p)) continue;
    if (g_vr.tipDev[i] != d && now >= g_vr.tipRetry[i]) {  // a new controller: its tip, once
      if (TipOf(d, &g_vr.tip[i])) {
        g_vr.tipDev[i] = d;
      } else {  // its model not known yet: the controller's own axes meanwhile
        g_vr.tip[i] = vrpose::Identity();
        g_vr.tipRetry[i] = now + 2000;
      }
    }
    p = vrpose::Mul(p, g_vr.tip[i]);
    if (vrpose::Hit(win, w, h, p, margin, 10) ||
        (handle && vrpose::Hit(grab, bw, bw * BarH() / kBarW, p, margin, 10))) {
      g_vr.aimDev = d;
      return true;
    }
  }
  return false;
}

// V-4: whether the headset may see the window (else its texture is not updated:
// the copy and SteamVR's copy of it). Unsure (no pose) is yes.
bool InSight() {
  if (g_vr.testAway || g_vr.benchAway || g_vr.hidden) return false;
  if (!g_vr.system || !g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return true;
  if (!g_vr.viewCone) {  // the headset's field of view, round, with a margin for a quick turn
    float cone = 0;
    for (vr::EVREye eye : {vr::Eye_Left, vr::Eye_Right}) {
      float l = 0, r = 0, t = 0, b = 0;
      g_vr.system->GetProjectionRaw(eye, &l, &r, &t, &b);
      vr::HmdMatrix34_t e = g_vr.system->GetEyeToHeadTransform(eye);  // canted displays: turned out
      float turn = std::acos(std::max(-1.0f, std::min(1.0f, e.m[2][2]))) * 180 / 3.14159265f;
      cone = std::max(cone, vrpose::ViewCone(l, r, t, b, turn, 15));
    }
    g_vr.viewCone = cone;
  }
  const Poses& poses = AllPoses();
  vrpose::Pose head, win;
  float w, h;
  if (!PoseOf(poses, vr::k_unTrackedDeviceIndex_Hmd, &head) || !WindowNow(poses, &win, &w, &h)) return true;
  return vrpose::InView(head, win, w, h, g_vr.viewCone);
}

// ---- D-2: the Discord window's notifications in VR ----

const int kToastW = 640;
const float kToastWidthM = 0.30f;
const ULONGLONG kToastMs = 7000;

// On a hand, shown when the wrist is looked at (V-3e).
bool GlancingHand() {
  return g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid && g.cfg.vrGlance && !g_vr.dashOpen;
}

// One line of the page's text: its line breaks and tabs as spaces.
std::wstring OneLine(std::wstring s) {
  for (wchar_t& c : s)
    if (c < L' ') c = L' ';
  return s;
}

// The notification's picture (RGBA, kToastW wide, *height high): who and where
// (its title), the message (its body), what to do (hint), on a dark card.
std::vector<uint8_t> ToastPixels(const std::wstring& title, const std::wstring& body, const std::wstring& hint,
                                 int* height) {
  const int w = kToastW, h = hint.empty() ? 112 : 150;
  *height = h;
  std::vector<uint8_t> rgba;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (dc && bmp && bits) {
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    std::memset(bits, 0, (size_t)w * h * 4);
    HFONT big = UiFont(30, FW_SEMIBOLD), mid = UiFont(24, FW_NORMAL), little = UiFont(20, FW_NORMAL);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    auto shape = [&](int l, int t, int r, int b, int round, COLORREF c) {
      HBRUSH br = CreateSolidBrush(c);
      HGDIOBJ old = SelectObject(dc, br);
      RoundRect(dc, l, t, r + 1, b + 1, round, round);
      SelectObject(dc, old);
      DeleteObject(br);
    };
    shape(0, 0, w, h, 40, RGB(30, 31, 36));
    shape(16, 18, 24, h - 18, 8, RGB(88, 101, 242));  // a mark: Discord's
    SetBkMode(dc, TRANSPARENT);
    const UINT line = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    auto text = [&](const std::wstring& t, HFONT f, COLORREF c, int top, int bottom) {
      HGDIOBJ old = SelectObject(dc, f);
      SetTextColor(dc, c);
      RECT r{44, top, w - 24, bottom};
      DrawTextW(dc, t.c_str(), (int)t.size(), &r, line);
      SelectObject(dc, old);
    };
    text(title.empty() ? std::wstring(L"Discord") : OneLine(title), big, RGB(242, 243, 245), 12, 56);
    text(OneLine(body), mid, RGB(200, 202, 208), 56, 98);
    if (!hint.empty()) text(hint, little, RGB(150, 160, 250), 104, 140);
    GdiFlush();
    rgba = Rgba(bits, w, h);  // round corners: clear
    SelectObject(dc, oldPen);
    for (HFONT f : {big, mid, little})
      if (f) DeleteObject(f);
    SelectObject(dc, oldBmp);
  }
  if (bmp) DeleteObject(bmp);
  if (dc) DeleteDC(dc);
  return rgba;
}

// It goes: its time is up, the Discord window was seen, or a newer one came.
// Opened (the wrist looked at): Discord shows that conversation, as when a
// notification is clicked on the desktop.
void CloseToast(bool open) {
  if (!g_vr.toastUntil) return;
  g_vr.toastUntil = 0;
  g_vr.toastStays = false;
  if (g_vr.overlay && g_vr.toast != vr::k_ulOverlayHandleInvalid) g_vr.overlay->HideOverlay(g_vr.toast);
  if (g_vr.toastOf) {
    if (open) g_vr.toastOf->ReportClicked();
    g_vr.toastOf->ReportClosed();
    g_vr.toastOf.Reset();
  }
}

// Each tick while one is shown. The window in sight: on a hand that is shown by
// a glance, the wrist was turned up for it (open); otherwise just seen (gone).
void ToastStep() {
  if (!g_vr.toastUntil) return;
  if (GetTickCount64() >= g_vr.toastUntil) CloseToast(false);
  else if (!g_vr.toastStays && InSight()) CloseToast(GlancingHand());
}

// A card under the eyes. A notification (n): not while the window is in sight;
// Float's own (stays): shown whatever is in sight, for ms.
bool ShowToast(ICoreWebView2Notification* n, const std::wstring& title, const std::wstring& body,
               const std::wstring& hint, bool stays = false, ULONGLONG ms = kToastMs) {
  if (!g_vr.overlay || g_vr.toast == vr::k_ulOverlayHandleInvalid) return false;
  CloseToast(false);  // a newer one in its place
  if (!stays && InSight()) return true;  // the window is in sight: its own unread marks say it
  int h = 0;
  std::vector<uint8_t> rgba = ToastPixels(title, body, hint, &h);
  if (rgba.empty()) return false;
  g_vr.overlay->SetOverlayRaw(g_vr.toast, rgba.data(), kToastW, h, 4);
  // Under the eyes, a little low: read without turning, the game still seen.
  vr::HmdMatrix34_t t = H(vrpose::At(0, -0.14f, -0.65f));
  g_vr.overlay->SetOverlayTransformTrackedDeviceRelative(g_vr.toast, vr::k_unTrackedDeviceIndex_Hmd, &t);
  g_vr.overlay->ShowOverlay(g_vr.toast);
  if (n) {
    g_vr.toastOf = ComPtr<ICoreWebView2Notification>::Ref(n);
    n->ReportShown();
  }
  g_vr.toastUntil = GetTickCount64() + ms;
  g_vr.toastStays = stays;
  return true;
}

// ---- G-0, #13 P0: what Float costs the game (VrBenchStart) ----
//
// 3 s to read the card, then 6 phases of 10 s, in the order shown, out of
// sight, hidden, hidden, out of sight, shown (each state twice, around the
// middle: a slow drift in the game weighs on them alike):
//   shown        as it is
//   out of sight as when nobody looks at it (V-4): the overlay keeps its last
//                picture, nothing is copied to it; the page is still drawn
//   hidden       no overlay, the page not drawn (WebView2's IsVisible false)
// In each, after 2 s to settle: SteamVR's timing of every frame and, each
// second, the GPU use, memory, CPU and page faults of all of Float's
// processes (both windows': FloatProcessSet), and what the capture did.
// Written to a JSON file next to Float.ini, and summed up on a card. Nothing
// of the pages (addresses, titles, messages) goes into it.

enum BenchState { kBenchShown, kBenchAway, kBenchHidden };
const int kBenchOrder[] = {kBenchShown, kBenchAway, kBenchHidden, kBenchHidden, kBenchAway, kBenchShown};
const int kBenchPhases = 6;
const wchar_t* const kBenchNames[] = {L"shown", L"away", L"hidden"};

void GlanceHand();
std::string ToUtf8(const std::wstring& w);
std::wstring JsonQuote(const std::wstring& s);

int BenchState() { return g_vr.benchPhase >= 0 ? kBenchOrder[g_vr.benchPhase] : kBenchShown; }

void BenchShow(int state) {
  g_vr.benchAway = state == kBenchAway;
  bool off = state == kBenchHidden;
  if (g_vr.benchOff == off) return;
  g_vr.benchOff = off;
  UpdatePageVisible();  // hidden: no frames to copy
  if (off) CloseToast(false);
  GlanceHand();
}

// SteamVR's timings since the phase settled (read overlapping; each frame once).
void BenchFrames(vrbench::Phase* p) {
  if (!g_vr.compositor) return;
  static vr::Compositor_FrameTiming t[128];
  t[0].m_nSize = sizeof(vr::Compositor_FrameTiming);
  uint32_t n = g_vr.compositor->GetFrameTimings(t, 128);
  for (uint32_t i = 0; i < n && i < 128; ++i) {
    if (t[i].m_nFrameIndex <= g_vr.benchFrom) continue;
    vrbench::Frame f;
    f.index = t[i].m_nFrameIndex;
    f.gameGpuMs = t[i].m_flPreSubmitGpuMs;
    f.compositorGpuMs = t[i].m_flCompositorRenderGpuMs;
    f.totalGpuMs = t[i].m_flTotalRenderGpuMs;
    f.dropped = t[i].m_nNumDroppedFrames > 0;
    f.reprojected = (t[i].m_nReprojectionFlags & (vr::VRCompositor_ReprojectionReason_Cpu |
                                                  vr::VRCompositor_ReprojectionReason_Gpu)) != 0;
    p->Add(f);
  }
}

uint64_t Since(uint64_t now, uint64_t from) { return now >= from ? now - from : 0; }  // a restarted capture: 0

// What the capture did since the phase settled: its frames, the copies, the textures to SteamVR.
void BenchCounts() {
  if (!g_vr.benchCountAt) return;
  vrbench::CaptureUse& c = g_vr.bench[BenchState()].capture;
  c.arrived += Since(g_vr.capture.Arrived(), g_vr.benchArrived0);
  c.copied += Since(g_vr.capture.Frames(), g_vr.benchCopied0);
  c.sent += Since(g_vr.sent, g_vr.benchSent0);
  c.dirtyArea += Since(g_vr.capture.DirtyArea(), g_vr.benchDirty0);
  c.frameArea += Since(g_vr.capture.FrameArea(), g_vr.benchArea0);
  c.ms += GetTickCount64() - g_vr.benchCountAt;
  g_vr.benchCountAt = 0;
}

// The first new picture since the phase began: copied when shown (what the
// headset sees again), else a frame of the capture (the page drawn).
void BenchFirstPicture(ULONGLONG now) {
  if (g_vr.benchFirstSeen) return;
  bool seen = BenchState() == kBenchShown ? g_vr.capture.Frames() > g_vr.benchCopiedStart
                                          : g_vr.capture.Arrived() > g_vr.benchArrivedStart;
  if (!seen) return;
  g_vr.benchFirstSeen = true;
  g_vr.bench[BenchState()].capture.firstPictureMs.back() = (long)(now - g_vr.benchPhaseAt);
}

// Each second: all of Float's processes, their sums, and (after the phase's
// first sample) their CPU and page faults since the last one. *pids: who they are.
void BenchProcesses(ULONGLONG now, std::vector<DWORD>* pids, std::vector<DWORD>* hosts) {
  std::vector<vrbench::Proc> set = FloatProcessSet(true);
  vrbench::MemUse& m = g_vr.bench[BenchState()].mem;
  m.Add(vrbench::TotalOf(set));
  if (g_vr.benchProcsAt) m.Add(vrbench::RatesBetween(g_vr.benchProcs, set, now - g_vr.benchProcsAt));
  for (const vrbench::Proc& p : set) {
    pids->push_back(p.pid);
    if (p.kind == vrbench::kHostMain || p.kind == vrbench::kHostDiscord) hosts->push_back(p.pid);  // #13 P2
  }
  g_vr.benchProcs = std::move(set);
  g_vr.benchProcsAt = now;
}

void BenchReset() {
  g_vr.benchAt = 0;
  g_vr.benchPhase = -1;
  g_vr.benchSettled = false;
  g_vr.benchCountAt = 0;
  g_vr.benchProcs.clear();
  g_vr.benchProcsAt = 0;
  if (g_vr.gpuCounters) GpuStatsClose();
  g_vr.gpuCounters = false;
  g_vr.capture.MeasureDirty(false);
}

// VR off or SteamVR gone while measuring: as before, nothing written.
void BenchStop() {
  if (!g_vr.benchAt) return;
  BenchReset();
  BenchShow(kBenchShown);
}

std::wstring SpreadJson(const std::vector<float>& v, const wchar_t* format = L"%.3f") {
  if (v.empty()) return L"null";  // not measured: not zero
  vrbench::Spread s = vrbench::SpreadOf(v);
  wchar_t f[64], b[96];
  std::swprintf(f, 64, L"{\"median\": %ls, \"p95\": %ls}", format, format);
  std::swprintf(b, 96, f, s.median, s.p95);
  return b;
}

std::wstring FramesJson(const vrbench::Phase& p, float vrbench::Frame::*m) {
  std::vector<float> v;
  for (const vrbench::Frame& f : p.frames) v.push_back(f.*m);
  return SpreadJson(v);
}

std::wstring PhaseJson(const vrbench::Phase& p) {
  wchar_t b[512];
  std::swprintf(b, 512, L"{\"frames\": %u, \"dropped\": %d, \"reprojected\": %d, ", (unsigned)p.frames.size(),
                p.Dropped(), p.Reprojected());
  std::wstring j = b;
  if (p.frames.empty()) j = L"{\"frames\": 0, \"dropped\": null, \"reprojected\": null, ";  // no timings: not none dropped
  j += L"\"gameGpuMs\": " + FramesJson(p, &vrbench::Frame::gameGpuMs) + L", \"compositorGpuMs\": " +
       FramesJson(p, &vrbench::Frame::compositorGpuMs) + L", \"totalGpuMs\": " +
       FramesJson(p, &vrbench::Frame::totalGpuMs) + L",\n    \"gpu\": ";
  vrbench::GpuUse u = p.MeanGpu();
  if (u.samples) {
    std::swprintf(b, 512,
                  L"{\"samples\": %d, \"engine3d\": %.2f, \"copy\": %.2f, \"videoDecode\": %.2f, \"other\": %.2f, "
                  L"\"vramDedicatedMB\": %.1f, \"vramSharedMB\": %.1f, \"hostVramDedicatedMB\": %.1f, "
                  L"\"hostVramSharedMB\": %.1f}",
                  u.samples, u.engine3d, u.copy, u.videoDecode, u.other, u.dedicatedMB, u.sharedMB, u.hostDedicatedMB,
                  u.hostSharedMB);
    j += b;
  } else {
    j += L"null";
  }
  const vrbench::MemUse& m = p.mem;
  j += L",\n    \"memory\": ";
  if (m.Samples()) {
    std::swprintf(b, 512, L"{\"samples\": %d, \"processes\": %d, \"unread\": %d, \"kinds\": {", m.Samples(),
                  m.processes, m.unread);
    j += b;
    bool first = true;
    for (int k = 0; k < vrbench::kKinds; ++k) {
      if (!m.kinds[k]) continue;
      std::swprintf(b, 512, L"%ls\"%hs\": %d", first ? L"" : L", ", vrbench::KindName(k), m.kinds[k]);
      j += b;
      first = false;
    }
    j += L"}, \"wsMB\": " + SpreadJson(m.wsMB, L"%.1f") + L", \"privateWsMB\": " + SpreadJson(m.privateWsMB, L"%.1f") +
         L", \"commitMB\": " + SpreadJson(m.commitMB, L"%.1f") + L", \"cpuPercent\": " +
         SpreadJson(m.cpuPercent, L"%.1f") + L", \"pageFaultsPerSecond\": " + SpreadJson(m.faultsPerSecond, L"%.0f") +
         L"}";
  } else {
    j += L"null";
  }
  const vrbench::CaptureUse& c = p.capture;
  j += L",\n    \"capture\": ";
  if (c.ms) {
    std::swprintf(b, 512,
                  L"{\"seconds\": %.1f, \"framesPerSecond\": %.1f, \"copiesPerSecond\": %.1f, "
                  L"\"toSteamVrPerSecond\": %.1f, \"firstPictureMs\": [",
                  c.ms / 1000.0, c.PerSecond(c.arrived), c.PerSecond(c.copied), c.PerSecond(c.sent));
    j += b;
    for (size_t i = 0; i < c.firstPictureMs.size(); ++i)
      j += (i ? L", " : L"") + (c.firstPictureMs[i] < 0 ? std::wstring(L"null") : std::to_wstring(c.firstPictureMs[i]));
    j += L"], \"dirtyShare\": ";  // #13 P2: the frames' changed share (null: Windows did not say)
    if (c.DirtyShare() < 0) {
      j += L"null}";
    } else {
      std::swprintf(b, 512, L"%.3f}", c.DirtyShare());
      j += b;
    }
  } else {
    j += L"null";
  }
  // The page's video (the window measured; the Discord window has none).
  const vrbench::VideoUse& v = p.video;
  j += L",\n    \"video\": ";
  if (v.wallS > 0) {
    std::swprintf(b, 512,
                  L"{\"readings\": %d, \"seconds\": %.1f, \"playedPerSecond\": %.2f, \"framesPerSecond\": %.1f, "
                  L"\"droppedFrames\": %llu, \"size\": [%d, %d]}",
                  v.reads, v.wallS, v.playedS / v.wallS, v.frames / v.wallS, (unsigned long long)v.dropped, v.width,
                  v.height);
    j += b;
  } else {
    j += L"null";
  }
  return j + L"}";
}

// The result next to Float.ini: vr-bench[-discord]-YYYYMMDD-HHMMSS.json. Its name, or "".
std::wstring BenchWrite() {
  SYSTEMTIME st;
  GetLocalTime(&st);
  wchar_t stamp[32];
  wsprintfW(stamp, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  std::wstring name = std::wstring(g.discord ? L"vr-bench-discord-" : L"vr-bench-") + stamp + L".json";
  size_t slash = g.iniPath.find_last_of(L"\\/");
  std::wstring path = (slash == std::wstring::npos ? std::wstring(L".") : g.iniPath.substr(0, slash)) + L"\\" + name;
  char model[128] = "";
  float hz = 0;
  uint32_t rw = 0, rh = 0;
  if (g_vr.system) {
    g_vr.system->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_ModelNumber_String, model,
                                                sizeof model);
    hz = g_vr.system->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_DisplayFrequency_Float);
    g_vr.system->GetRecommendedRenderTargetSize(&rw, &rh);
  }
  RECT c = WebViewRect();
  SIZE tex = g_vr.capture.TextureSize();
  const vrbench::CaptureUse& shown = g_vr.bench[kBenchShown].capture;
  wchar_t head[1536];
  std::swprintf(head, 1536,
                L"{\n  \"float\": \"%hs\",\n  \"exe\": \"%ls\",\n  \"window\": \"%ls\",\n"
                L"  \"windows\": {\"main\": %ls, \"discord\": %ls},\n  \"gpuYielded\": %ls,\n"
                L"  \"hmd\": %ls,\n  \"refreshHz\": %.1f,\n"
                L"  \"renderTarget\": [%u, %u],\n  \"page\": [%ld, %ld],\n  \"texture\": [%ld, %ld],\n"
                L"  \"overlayWidthCm\": %d,\n  \"attach\": %d,\n  \"glance\": %d,\n  \"maxFps\": %d,\n"
                L"  \"pixelDensity\": %d,\n  \"pictureScale\": %.3f,\n"
                L"  \"picturesPerSecond\": %.1f,\n  \"gpuCounters\": %ls,\n"
                L"  \"frameTimings\": %ls,\n  \"minUpdateInterval\": %ls,\n"
                L"  \"order\": [\"shown\", \"away\", \"hidden\", \"hidden\", \"away\", \"shown\"],\n"
                L"  \"phaseSeconds\": %.1f,\n  \"settleSeconds\": %.1f,\n",
                FLOAT_VER_LABEL, kAppName, g.discord ? L"discord" : L"main",
                FindWindowW(kMainClass, nullptr) ? L"true" : L"false",
                FindWindowW(kDiscordClass, nullptr) ? L"true" : L"false", VrGpuYielded() ? L"true" : L"false",
                JsonQuote(Utf8ToWide(model)).c_str(), hz, rw, rh,
                (long)(c.right - c.left), (long)(c.bottom - c.top), tex.cx, tex.cy, ActiveWidth(), g.cfg.vrAttach,
                g.cfg.vrGlance ? 1 : 0, kVrEdition ? g.cfg.vrMaxFps : 0, kVrEdition ? g.cfg.vrPixelDensity : 0,
                WindowPicture(), shown.PerSecond(shown.copied), g_vr.gpuCounters ? L"true" : L"false",
                g_vr.compositor ? L"true" : L"false", g_vr.capture.IntervalSupported() ? L"true" : L"false",
                g_vr.benchPhaseMs / 1000.0, g_vr.benchSettleMs / 1000.0);
  std::wstring json = head;
  for (int k = kBenchShown; k <= kBenchHidden; ++k)
    json += L"  \"" + std::wstring(kBenchNames[k]) + L"\": " + PhaseJson(g_vr.bench[k]) + L",\n";
  json += L"  \"summary\": " + JsonQuote(vrbench::Summary(g_vr.bench[kBenchShown], g_vr.bench[kBenchHidden])) + L"\n}\n";
  std::string u = ToUtf8(json);
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return L"";
  DWORD w = 0;
  BOOL ok = WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr);
  CloseHandle(f);
  return ok ? name : L"";
}

void BenchFinish() {
  BenchFrames(&g_vr.bench[BenchState()]);  // the last phase's last frames
  BenchCounts();
  g_vr.bench[BenchState()].video.Close();
  std::wstring name = BenchWrite();
  g_vr.benchFile = name;
  BenchReset();
  BenchShow(kBenchShown);
  ShowToast(nullptr, L"VR の負荷（Float を出した分）",
            vrbench::Summary(g_vr.bench[kBenchShown], g_vr.bench[kBenchHidden]),
            name.empty() ? L"結果を保存できませんでした" : L"保存：" + name, true, 20000);
}

// Each tick while measuring.
void BenchStep() {
  if (!g_vr.benchAt) return;
  ULONGLONG now = GetTickCount64(), t = now - g_vr.benchAt;
  if (t < g_vr.benchLeadMs) return;
  int k = (int)((t - g_vr.benchLeadMs) / g_vr.benchPhaseMs);
  if (k >= kBenchPhases) {
    BenchFinish();
    return;
  }
  if (k != g_vr.benchPhase) {  // the next phase: what is left of the last one, then its state
    if (g_vr.benchPhase >= 0) BenchFrames(&g_vr.bench[BenchState()]);
    BenchCounts();
    g_vr.bench[BenchState()].video.Close();
    if (g_vr.benchPhase < 0) CloseToast(false);  // the card that said it starts
    g_vr.benchPhase = k;
    g_vr.benchSettled = false;
    g_vr.benchPhaseAt = now;
    g_vr.benchArrivedStart = g_vr.capture.Arrived();
    g_vr.benchCopiedStart = g_vr.capture.Frames();
    g_vr.benchFirstSeen = false;
    g_vr.bench[BenchState()].capture.firstPictureMs.push_back(-1);
    g_vr.benchProcs.clear();
    g_vr.benchProcsAt = 0;
    BenchShow(BenchState());
  }
  BenchFirstPicture(now);
  vrbench::Phase& phase = g_vr.bench[BenchState()];
  if (!g_vr.benchSettled) {
    if ((t - g_vr.benchLeadMs) % g_vr.benchPhaseMs < g_vr.benchSettleMs) return;
    g_vr.benchSettled = true;
    g_vr.benchFrom = 0;
    vr::Compositor_FrameTiming last{};
    last.m_nSize = sizeof(last);
    if (g_vr.compositor && g_vr.compositor->GetFrameTiming(&last, 0)) g_vr.benchFrom = last.m_nFrameIndex;
    std::vector<DWORD> pids, hosts;
    BenchProcesses(now, &pids, &hosts);
    RunScript(L"window.__float&&__float.stats()");  // the video's progress: VrBenchVideo
    vrbench::GpuUse skip;
    if (g_vr.gpuCounters) GpuStatsSample(pids, &skip, hosts);  // the counters' interval starts here
    g_vr.benchArrived0 = g_vr.capture.Arrived();
    g_vr.benchCopied0 = g_vr.capture.Frames();
    g_vr.benchDirty0 = g_vr.capture.DirtyArea();
    g_vr.benchArea0 = g_vr.capture.FrameArea();
    g_vr.benchSent0 = g_vr.sent;
    g_vr.benchCountAt = now;
    g_vr.benchSampled = g_vr.benchFramesRead = now;
    return;
  }
  // SteamVR keeps the last 128 frames: read twice a second (up to 240 Hz); the counters once a second.
  if (now - g_vr.benchFramesRead >= 500) {
    g_vr.benchFramesRead = now;
    BenchFrames(&phase);
  }
  if (now - g_vr.benchSampled < 1000) return;
  g_vr.benchSampled = now;
  std::vector<DWORD> pids, hosts;
  BenchProcesses(now, &pids, &hosts);
  RunScript(L"window.__float&&__float.stats()");
  vrbench::GpuUse u;
  if (g_vr.gpuCounters && GpuStatsSample(pids, &u, hosts)) phase.AddGpu(u);
}

// V-3e: on a hand (VrGlance), the window shows as a watch does: once the wrist
// has been turned up to the eyes and looked at for 150 ms, kept while it stays
// roughly so (or the laser, the trigger or the keyboard is on it), hidden 400 ms
// after. Always shown with the dashboard open, in the room, or VrGlance=0.
// Hidden, it gets no texture (InSight), no laser and no bar.
void GlanceHand() {
  if (!g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  bool on = true;
  if (g_vr.onHand != vr::k_unTrackedDeviceIndexInvalid && g.cfg.vrGlance && !g_vr.dashOpen) {
    ULONGLONG now = GetTickCount64();
    const Poses& poses = AllPoses();
    vrpose::Pose head, hand;
    if (!PoseOf(poses, vr::k_unTrackedDeviceIndex_Hmd, &head) || !PoseOf(poses, g_vr.onHand, &hand)) {
      on = !g_vr.hidden;  // not tracked for a moment: as it is
    } else {
      vrpose::Pose win = vrpose::Mul(hand, HandOffset());
      bool busy = g_vr.laser || g_vr.press.down || g_vr.keyboardUp || (g_vr.mouseTick && now - g_vr.mouseTick < 1500);
      on = g_vr.glance.Update(true, vrpose::WristLook(head, win, 45, 30, 0.8f),
                              vrpose::WristLook(head, win, 65, 50, 1.0f) || busy, now);
    }
  } else {
    g_vr.glance = vrpose::Aim{};  // back on a hand: hidden until looked at
  }
  if (g_vr.benchOff) on = false;  // G-0: hidden for the measurement
  if (on == !g_vr.hidden) return;  // as it is
  g_vr.hidden = !on;
  if (on) g_vr.overlay->ShowOverlay(g_vr.handle);
  else g_vr.overlay->HideOverlay(g_vr.handle);
  PlaceGrab();
}

// Each frame: the laser out while a controller points at Float, back in when not.
void AimLaser() {
  if (!g_vr.overlay || !g_vr.system || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  ULONGLONG now = GetTickCount64();
  bool can = g.cfg.vrInGame && !g_vr.dashOpen && !g_vr.hidden;
  bool pointed = can && PointedAt(g_vr.laser ? 0.10f : 0.02f);
  bool busy = (g_vr.mouseTick && now - g_vr.mouseTick < 1500) || g_vr.press.down ||
              g_vr.holder != vr::k_unTrackedDeviceIndexInvalid || g_vr.keyboardUp;
  SetLaser(g_vr.aim.Update(can, pointed, busy, now));
}

// #13 P1: Float in use in VR: the laser on it, the trigger, the keyboard, the
// tab, the bar's menu, kanji to choose, the window held.
bool InUse(ULONGLONG now) {
  return g_vr.laser || g_vr.press.down || g_vr.keyboardUp || g_vr.dashShown || g_vr.menu || !g_vr.cands.empty() ||
         g_vr.holder != vr::k_unTrackedDeviceIndexInvalid || (g_vr.mouseTick && now - g_vr.mouseTick < 1500);
}

// #13 P1, FloatVR off the screens (VrRestAway): out of the headset's sight (or
// the hand's window not looked at) for 2 s and not in use, the page rests: not
// drawn (WebView2 hidden), so no frames and no GPU work for them; its video and
// sound go on. Back in sight it is drawn at once; VR keeps the last picture
// until the new one (WokenUp), and the trigger does not click till then.
// Not while measuring (G-0 shows and hides it itself), nor with the page on the desktop.
const ULONGLONG kRestMs = 2000;

void RestStep() {
  ULONGLONG now = GetTickCount64();
  bool use = InUse(now);
  WindowVrUse(use ? 1 : 0);  // TrimInBackground counts from the end of use
  bool can = kVrEdition && g.cfg.vrRestAway && WindowParked() && !g_vr.benchAt &&
             ((g_vr.overlay && g_vr.handle != vr::k_ulOverlayHandleInvalid) || g_vr.captureOnly);
  bool away = can && !use && !InSight();
  if (!away) g_vr.awayAt = 0;
  else if (!g_vr.awayAt) g_vr.awayAt = now;
  bool rest = away && now - g_vr.awayAt >= kRestMs;
  // #13 P2: resting long (a minute): the capture's frame pool goes too (its buffers on the GPU).
  if (rest && g_vr.resting && now - g_vr.restAt >= g_vr.releaseMs) g_vr.capture.Pause();
  if (rest == g_vr.resting) return;
  g_vr.resting = rest;
  g_vr.restAt = rest ? now : 0;
  g_vr.wokeAt = rest ? 0 : now;
  g_vr.drawnAt = 0;
#ifdef FLOAT_SELFTEST
  g_vr.testWokeFrom = g_vr.wokeAt;
  g_vr.testWokeMs = -1;
#endif
  if (!rest) {
    std::wstring error;  // failed: no new pictures (the last one stays in VR)
    g_vr.capture.Resume(&error);
  }
  UpdatePageVisible();
}

// #13 P2: Windows makes the capture's frames no more often than this
// (MinUpdateInterval, Windows 11 24H2; elsewhere as before): fewer frames made
// for the capture where the desktop composes far more often than VrMaxFps (a
// 120 or 144 Hz screen), and 4 a second while nobody sees the window (V-4: none
// copied; the newest is copied when it is seen again, at most 250 ms old, then
// the next comes). In sight, 0.6 of VrMaxFps's interval (30 fps: 20 ms; a
// 60 Hz desktop's frames halved, 120 Hz: 40 a second, 144 Hz: 48): frames come
// on the desktop's refresh, a little uneven, and one a few ms early is dropped,
// the next coming a refresh or more later. With the whole interval (tried) CI
// sent 22 of 30 a second, with 3/4 of it 25. G-4's cap itself is CopyDue's.
const double kAwayFrameMs = 250, kPaceShare = 0.6;

void PaceCapture() {
  double ms = 0;
  if (!g_vr.dashShown && !InSight()) ms = kAwayFrameMs;
  else if (kVrEdition && g.cfg.vrMaxFps > 0) ms = kPaceShare * 1000.0 / g.cfg.vrMaxFps;
  g_vr.capture.SetInterval(ms);
}

// ---- V-3b: the tab's toolbar, SteamVR's keyboard ----

// #9: a slot of the tab's toolbar: a tool, or with the menu open an item of its
// page, "next" (more than a page) or, last as ever, the menu's button (lit: it
// closes it). enabled: not greyed; on: lit.
const int kDashItems = kTools - 2;  // the menu's items on a page
std::wstring DashSlotName(int i, const std::vector<MenuItem>& items, bool* enabled, bool* on) {
  *enabled = true;
  *on = false;
  if (!g_vr.dashMenu) return ToolName(i);
  if (i == kToolMenu) {
    *on = true;
    return ToolName(kToolMenu);
  }
  if (i == kTools - 2) return (int)items.size() > kDashItems ? L"次へ" : L"";
  size_t k = (size_t)(g_vr.dashPage * kDashItems + i);
  if (k >= items.size()) return L"";
  *enabled = items[k].enabled;
  return items[k].name;
}

// The toolbar, drawn with GDI into the tab's texture under the page.
void DrawBar() {
  ID3D11DeviceContext* ctx = g_vr.capture.Context();
  const LONG w = g_vr.dashTexSize.cx, h = g_vr.dashTexSize.cy - g_vr.dashPageH;
  if (!g_vr.dashTex || !ctx || w <= 0 || h <= 0) return;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (dc && bmp && bits) {
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    NONCLIENTMETRICSW nm{};
    nm.cbSize = sizeof(nm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(nm), &nm, 0);
    LOGFONTW lf = nm.lfMessageFont;  // the user's UI font: it has their language's glyphs
    lf.lfHeight = -std::max<LONG>(10, std::min<LONG>(h * 2 / 5, w / kTools / 5));
    lf.lfWeight = FW_SEMIBOLD;
    lf.lfQuality = ANTIALIASED_QUALITY;  // not ClearType: the picture is not seen on this screen
    HFONT font = CreateFontIndirectW(&lf);
    lf.lfHeight = lf.lfHeight * 7 / 10;  // for a name too long for its button (the menu's)
    lf.lfWeight = FW_NORMAL;
    HFONT narrow = CreateFontIndirectW(&lf);
    HGDIOBJ oldFont = SelectObject(dc, font);
    RECT all{0, 0, w, h};
    HBRUSH bg = CreateSolidBrush(RGB(24, 24, 28));
    HBRUSH hi = CreateSolidBrush(RGB(72, 72, 88));
    FillRect(dc, &all, bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(236, 236, 242));
    HBRUSH lit = CreateSolidBrush(RGB(44, 72, 120));
    std::vector<MenuItem> items;
    if (g_vr.dashMenu) items = MenuItems();
    for (int i = 0; i < kTools; ++i) {
      RECT r{w * i / kTools, 0, w * (i + 1) / kTools, h};
      RECT f{r.left + 2, 2, r.right - 2, h - 2};
      bool enabled = true, on = false;
      std::wstring name = DashSlotName(i, items, &enabled, &on);
      if (i == g_vr.hover && enabled && !name.empty()) FillRect(dc, &f, hi);
      else if (on) FillRect(dc, &f, lit);
      SetTextColor(dc, enabled ? RGB(236, 236, 242) : RGB(120, 120, 128));
      SIZE ext{};
      GetTextExtentPoint32W(dc, name.c_str(), (int)name.size(), &ext);
      bool tight = ext.cx > r.right - r.left - 4;
      if (tight) SelectObject(dc, narrow);
      DrawTextW(dc, name.c_str(), (int)name.size(), &r,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
      if (tight) SelectObject(dc, font);
    }
    DeleteObject(lit);
    GdiFlush();
    uint8_t* p = static_cast<uint8_t*>(bits);
    for (LONG i = 0; i < w * h; ++i) p[i * 4 + 3] = 255;  // GDI leaves alpha 0
    D3D11_BOX box{0, (UINT)g_vr.dashPageH, 0, (UINT)w, (UINT)(g_vr.dashPageH + h), 1};
    ctx->UpdateSubresource(g_vr.dashTex, 0, &box, bits, (UINT)w * 4, 0);
    DeleteObject(hi);
    DeleteObject(bg);
    SelectObject(dc, oldFont);
    if (font) DeleteObject(font);
    if (narrow) DeleteObject(narrow);
    SelectObject(dc, oldBmp);
  }
  if (bmp) DeleteObject(bmp);
  if (dc) DeleteDC(dc);
}

void SetDashTexture() {
  if (!g_vr.overlay || !g_vr.dashTex || !g_vr.dashShown) return;
  vr::Texture_t t{g_vr.dashTex, vr::TextureType_DirectX, vr::ColorSpace_Auto};
  g_vr.overlay->SetOverlayTexture(g_vr.dash, &t);
}

// The tab's picture: the page from the capture's last frame (a GPU copy), the
// toolbar under it (drawn again only when it changes).
void ShowDash() {
  ID3D11Texture2D* frame = g_vr.capture.Texture();
  ID3D11Device* dev = g_vr.capture.Device();
  ID3D11DeviceContext* ctx = g_vr.capture.Context();
  if (!frame || !dev || !ctx || !g_vr.overlay || g_vr.dash == vr::k_ulOverlayHandleInvalid) return;
  SIZE tex = g_vr.capture.TextureSize();
  RECT c = WebViewRect(), w{};
  GetClientRect(g.hwnd, &w);
  if (w.right <= 0 || w.bottom <= 0 || c.right <= c.left || c.bottom <= c.top) return;
  D3D11_BOX box{UINT(c.left * tex.cx / w.right), UINT(c.top * tex.cy / w.bottom), 0,
                UINT(c.right * tex.cx / w.right), UINT(c.bottom * tex.cy / w.bottom), 1};
  LONG pw = (LONG)(box.right - box.left), ph = (LONG)(box.bottom - box.top);
  if (pw <= 0 || ph <= 0) return;
  LONG bar = std::max<LONG>(32, pw / 12);
  if (!g_vr.dashTex || g_vr.dashTexSize.cx != pw || g_vr.dashTexSize.cy != ph + bar) {
    Release(g_vr.dashTex);
    D3D11_TEXTURE2D_DESC d{};
    frame->GetDesc(&d);
    d.Width = (UINT)pw;
    d.Height = (UINT)(ph + bar);
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &g_vr.dashTex))) {
      g_vr.dashTex = nullptr;
      return;
    }
    g_vr.dashTexSize = SIZE{pw, ph + bar};
    g_vr.dashPageH = ph;
    // Mouse coordinates: the page's pixels (what PointAt takes), the toolbar under them.
    g_vr.dashWidth = (float)(c.right - c.left);
    g_vr.barHeight = (float)bar * (c.bottom - c.top) / ph;
    vr::HmdVector2_t scale{{g_vr.dashWidth, (float)(c.bottom - c.top) + g_vr.barHeight}};
    g_vr.overlay->SetOverlayMouseScale(g_vr.dash, &scale);
    DrawBar();
  }
  ctx->CopySubresourceRegion(g_vr.dashTex, 0, 0, 0, 0, frame, 0, &box);
  SetDashTexture();
}

void SetHover(int i) {
  if (i == g_vr.hover) return;
  g_vr.hover = i;
  DrawBar();
  SetDashTexture();
}

std::string ToUtf8(const std::wstring& w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  if (n) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

void ShowKeyboard(uint64_t what, const std::wstring& text, bool single) {
  ClearCandidates();
  g_vr.keyboard = what;
  g_vr.editSingle = single;
  g_vr.keyboardText = text;
  if (!g_vr.overlay) return;  // the self-test: no SteamVR
  vr::VROverlayHandle_t on = g_vr.pressOn != vr::k_ulOverlayHandleInvalid ? g_vr.pressOn : g_vr.dash;
  g_vr.overlay->ShowKeyboardForOverlay(
      on, vr::k_EGamepadTextInputModeNormal,
      single ? vr::k_EGamepadTextInputLineModeSingleLine : vr::k_EGamepadTextInputLineModeMultipleLines,
      vr::KeyboardFlag_Modal, what == kKeyNavigate ? "検索する言葉または URL" : "", 1000, ToUtf8(text).c_str(), what);
}

std::wstring JsonQuote(const std::wstring& s) {
  std::wstring o = L"\"";
  for (wchar_t ch : s) {
    if (ch == L'"' || ch == L'\\') {
      o += L'\\';
      o += ch;
    } else if (ch < 0x20) {
      wchar_t b[8];
      wsprintfW(b, L"\\u%04x", (unsigned)ch);
      o += b;
    } else {
      o += ch;
    }
  }
  return o + L"\"";
}

// What SteamVR's keyboard gave: like the address bar, or typed into the text
// field (all of its text replaced, then Enter for one line, which sends a form).
// Text from the keyboard, or a picked candidate: searched / opened (the search
// button), or in place of the text field's text (Enter after it if asked).
void PutText(uint64_t what, const std::wstring& text, bool enter) {
  if (what == kKeyNavigate) {
    if (!text.empty()) Navigate(text);
    return;
  }
  if (what != kKeyEdit || !g.wv) return;
  std::wstring insert = L"{\"text\":" + JsonQuote(text) + L"}";
  // Only into a text field still focused (not onto a link the page moved the focus to).
  g.wv->ExecuteScript(
      L"(()=>{const e=document.activeElement;if(!e||!(e.isContentEditable||/^(INPUT|TEXTAREA)$/.test(e.tagName)))"
      L"return false;if(e.select)e.select();else document.execCommand('selectAll');return true})()",
      Callback<ICoreWebView2ExecuteScriptCompletedHandler>([insert, enter](HRESULT, LPCWSTR r) -> HRESULT {
        if (!g.wv || !r || wcscmp(r, L"true") != 0) return S_OK;
        g.wv->CallDevToolsProtocolMethod(
            L"Input.insertText", insert.c_str(),
            Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([enter](HRESULT, LPCWSTR) -> HRESULT {
              if (!enter) return S_OK;
              Cdp(L"Input.dispatchKeyEvent",
                  L"{\"type\":\"keyDown\",\"key\":\"Enter\",\"code\":\"Enter\",\"windowsVirtualKeyCode\":13,\"text\":\"\\r\"}");
              Cdp(L"Input.dispatchKeyEvent",
                  L"{\"type\":\"keyUp\",\"key\":\"Enter\",\"code\":\"Enter\",\"windowsVirtualKeyCode\":13}");
              return S_OK;
            }).Get());
        return S_OK;
      }).Get());
}

// ---- V-3f: Japanese input ----
// SteamVR's keyboard has no Japanese input: romaji typed on it is made
// hiragana (kana.h) and converted by the system's Japanese IME (kanji.h), word
// by word. The best is put in the text field, without Enter; the bar shows it
// with the other candidates (the hiragana, the katakana, as typed) until one is
// picked (then Enter, or the search), for 30 s at most.

void ClearCandidates() {
  kanji::Cancel();
  g_vr.words.clear();
  g_vr.answers.clear();
  if (g_vr.cands.empty()) return;
  g_vr.cands.clear();
  ++g_vr.candsLook;
  g_vr.barHover = g_vr.barPress = kBarNone;
  DrawGrab();
  PlaceGrab();
}

// The IME has answered for every word (or given up): the candidates for the whole text.
void ShowCandidates() {
  std::vector<std::wstring> c;
  auto add = [&](const std::wstring& s) {
    if (!s.empty() && std::find(c.begin(), c.end(), s) == c.end()) c.push_back(s);
  };
  std::wstring hira, best;
  for (size_t i = 0; i < g_vr.words.size(); ++i) {
    hira += (i ? L" " : L"") + g_vr.words[i];
    const auto& a = i < g_vr.answers.size() ? g_vr.answers[i] : std::vector<std::wstring>{};
    best += (i ? L" " : L"") + (a.empty() ? g_vr.words[i] : a[0]);
  }
  if (g_vr.words.size() == 1 && !g_vr.answers.empty())
    for (const auto& s : g_vr.answers[0]) add(s);
  else
    add(best);
  add(hira);
  add(kana::ToKatakana(hira));
  if (c.size() > kMaxCands - 1) c.resize(kMaxCands - 1);
  add(g_vr.typed);  // always there: it may have been English after all
  g_vr.words.clear();
  g_vr.answers.clear();
  g_vr.cands = c;
  g_vr.candsUntil = GetTickCount64() + 30000;
  ++g_vr.candsLook;
  if (g_vr.typedFor == kKeyEdit) PutText(kKeyEdit, c[0], false);  // to be seen in place, not sent yet
  g_vr.barHover = g_vr.barPress = kBarNone;
  DrawGrab();
  PlaceGrab();
}

void PickCandidate(int i) {
  if (i < 0 || i >= (int)g_vr.cands.size()) return;
  std::wstring s = g_vr.cands[i];
  uint64_t what = g_vr.typedFor;
  bool enter = g_vr.typedSingle;
  ClearCandidates();
  PutText(what, s, enter);
}

// Each frame: the next word to the IME once it answered (2 s at most a word),
// the candidates out when all have; gone after 30 s.
void JapaneseStep() {
  ULONGLONG now = GetTickCount64();
  if (!g_vr.cands.empty() && now > g_vr.candsUntil) ClearCandidates();
  if (g_vr.words.empty()) return;
  std::vector<std::wstring> got;
  if (!kanji::Poll(&got)) {
    if (now - g_vr.askedAt < 2000) return;
    kanji::Cancel();
  }
  g_vr.answers.push_back(got);
  while (g_vr.answers.size() < g_vr.words.size()) {
    if (kanji::Start(g_vr.words[g_vr.answers.size()], 6)) {
      g_vr.askedAt = now;
      return;
    }
    g_vr.answers.emplace_back();  // could not ask: its hiragana
  }
  ShowCandidates();
}

void KeyboardText(uint64_t what, const std::wstring& text) {
  ClearCandidates();
  std::wstring reading;
  if (g.cfg.vrJapanese && (what == kKeyEdit || what == kKeyNavigate) && kana::Readings(text, &reading) &&
      kanji::Available()) {
    g_vr.typedFor = what;
    g_vr.typedSingle = g_vr.editSingle;
    g_vr.typed = text;
    for (size_t a = 0; a <= reading.size();) {  // the words, as Readings joined them
      size_t b = reading.find(L' ', a);
      if (b == std::wstring::npos) b = reading.size();
      if (b > a) g_vr.words.push_back(reading.substr(a, b - a));
      a = b + 1;
    }
    g_vr.askedAt = GetTickCount64();
    kanji::Start(g_vr.words[0], 6);  // if it cannot, JapaneseStep goes on with the hiragana
    return;
  }
  PutText(what, text, g_vr.editSingle);
}

void KeyboardDone(const vr::VREvent_t& e) {
  // Seen as an overlay event and a global one (handled once); not another program's keyboard.
  vr::VROverlayHandle_t on = e.data.keyboard.overlayHandle;
  if (g_vr.keyboard == kKeyNone || !g_vr.overlay || e.data.keyboard.uUserValue != g_vr.keyboard ||
      (on != vr::k_ulOverlayHandleInvalid && on != g_vr.handle && on != g_vr.dash))
    return;
  char text[4096] = "";
  g_vr.overlay->GetKeyboardText(text, sizeof(text));
  uint64_t what = g_vr.keyboard;
  g_vr.keyboard = kKeyNone;
  KeyboardText(what, Utf8ToWide(text));
}

void UseTool(int i) {
  switch (i) {
    case kToolFront: VrRecenter(); break;
    case kToolHand:
      g.cfg.vrAttach = (g.cfg.vrAttach + 1) % 3;
      Place();
      ApplyLook();
      DrawBar();  // the button's name
      SetDashTexture();
      break;
    case kToolSmaller:
    case kToolLarger: {
      int& w = ActiveWidth();
      int lo = g.cfg.vrAttach ? 5 : 20, hi = g.cfg.vrAttach ? 100 : 400;
      w = std::min(hi, std::max(lo, i == kToolLarger ? std::max(w + 1, w * 5 / 4) : w * 4 / 5));
      ApplyLook();
      break;
    }
    case kToolBack: PostMessageW(g.hwnd, WM_APP_CMD, IDM_BACK, 0); break;
    case kToolSearch:
      if (g.discord) {  // Ctrl+K: Discord's quick switcher, its box gets what is typed (and Enter)
        Cdp(L"Input.dispatchKeyEvent",
            L"{\"type\":\"rawKeyDown\",\"modifiers\":2,\"key\":\"k\",\"code\":\"KeyK\",\"windowsVirtualKeyCode\":75}");
        Cdp(L"Input.dispatchKeyEvent",
            L"{\"type\":\"keyUp\",\"modifiers\":2,\"key\":\"k\",\"code\":\"KeyK\",\"windowsVirtualKeyCode\":75}");
        ShowKeyboard(kKeyEdit, L"", true);
      } else {
        ShowKeyboard(kKeyNavigate, L"", true);
      }
      break;
    case kToolEnd:  // not from inside the timer
      PostMessageW(g.hwnd, WM_APP_CMD, kVrEdition ? IDM_EXIT : IDM_VR_TOGGLE, 0);
      break;
    case kToolMenu:  // #9: in the tab, its toolbar turns into the menu; under the window, rows open under the bar
      if (g_vr.pressOn != vr::k_ulOverlayHandleInvalid && g_vr.pressOn == g_vr.dash) {
        g_vr.dashMenu = !g_vr.dashMenu;
        g_vr.dashPage = 0;
        g_vr.closeArmed = 0;
        DrawBar();
        SetDashTexture();
      } else {
        SetMenu(!g_vr.menu);
      }
      break;
  }
}

// #9: a slot of the tab's toolbar used while the menu is in it.
void DashMenuSlot(int i) {
  std::vector<MenuItem> items = MenuItems();
  int pages = ((int)items.size() + kDashItems - 1) / kDashItems;
  if (i == kToolMenu) {
    g_vr.dashMenu = false;
  } else if (i == kTools - 2) {
    if (pages > 1) g_vr.dashPage = (g_vr.dashPage + 1) % pages;
  } else {
    size_t k = (size_t)(g_vr.dashPage * kDashItems + i);
    if (k < items.size() && UseMenuItem(items[k]) && !items[k].keep) g_vr.dashMenu = false;
  }
  if (!g_vr.dashMenu) g_vr.dashPage = 0;
  DrawBar();
  SetDashTexture();
}

// The laser on the toolbar: a button acts when the trigger is let go on it.
void ToolbarEvent(uint32_t type, float x, uint32_t button) {
  int i = g_vr.dashWidth > 0 ? std::min(kTools - 1, std::max(0, (int)(x * kTools / g_vr.dashWidth))) : -1;
  SetHover(i);
  if (button != vr::VRMouseButton_Left) return;
  if (type == vr::VREvent_MouseButtonDown) {
    g_vr.barDown = i;
  } else if (type == vr::VREvent_MouseButtonUp) {
    if (i >= 0 && i == g_vr.barDown) {
      g_vr.pressOn = g_vr.dash;
      if (g_vr.dashMenu) DashMenuSlot(i);
      else UseTool(i);
    }
    g_vr.barDown = -1;
  }
}

void OverlayEvents(vr::VROverlayHandle_t h) {
  if (h == vr::k_ulOverlayHandleInvalid) return;
  vr::VREvent_t e;
  while (g_vr.overlay && g_vr.overlay->PollNextOverlayEvent(h, &e, sizeof(e))) {
    switch (e.eventType) {
      case vr::VREvent_MouseMove:
      case vr::VREvent_MouseButtonDown:
      case vr::VREvent_MouseButtonUp: {
        float x = e.data.mouse.x, y = e.data.mouse.y;
        if (h == g_vr.dash) {
          if (!g_vr.press.down && y < g_vr.barHeight) {  // the toolbar (0,0 is the bottom left)
            ToolbarEvent(e.eventType, x, e.data.mouse.button);
            break;
          }
          SetHover(-1);
          y = std::max(0.0f, y - g_vr.barHeight);
        }
        if (e.eventType == vr::VREvent_MouseButtonDown) g_vr.pressOn = h;
        if (h == g_vr.handle) g_vr.mouseTick = GetTickCount64();
        PointAt(x, y);
        Pointer(e.eventType, e.data.mouse.button, 0);
        break;
      }
      case vr::VREvent_ScrollDiscrete:
        if (h != g_vr.dash || g_vr.hover < 0) Pointer(e.eventType, 0, e.data.scroll.ydelta);
        break;
      case vr::VREvent_MouseLeave:  // a held trigger lets go where the laser left
        if (h == g_vr.handle) g_vr.mouseTick = 0;
        if (h == g_vr.dash) {
          SetHover(-1);
          g_vr.barDown = -1;
        }
        PointerLetGo();
        break;
      case vr::VREvent_KeyboardDone:
        KeyboardDone(e);
        break;
      case vr::VREvent_OverlayShown:
      case vr::VREvent_OverlayHidden:
        if (h == g_vr.dash) {
          g_vr.dashShown = e.eventType == vr::VREvent_OverlayShown;
          ShowDash();  // the last picture at once, not at the next frame
        }
        break;
    }
  }
}

// The timer at this pace (kVrTimer: started, or its interval changed).
void Pace(UINT ms) {
  if (ms == g_vr.tickMs || !g.hwnd) return;
  g_vr.tickMs = ms;
  SetTimer(g.hwnd, kVrTimer, ms, nullptr);
}

// G-3, FloatVR in VR: Chromium's GPU process and this one below normal in the GPU's
// scheduler, so that the game's frames go first. Kept (FloatVR is for VR); checked
// again every few seconds, as the GPU process may have been started again.
void YieldGpu() {
  if (!kVrEdition || !g.cfg.vrYieldGpu) return;
  if (!g_vr.yieldedSelf) g_vr.yieldedSelf = GpuSetPriority(GetCurrentProcessId(), kGpuBelowNormal);
  DWORD pid = BrowserGpuProcess();
  if (pid && pid != g_vr.yieldedGpu && GpuSetPriority(pid, kGpuBelowNormal)) g_vr.yieldedGpu = pid;
}

// Off SteamVR: the overlays, the DLL and the capture go. Whether VR is wanted is left as it is.
void Disconnect() {
  if (g.hwnd) KillTimer(g.hwnd, kVrTimer);
  g_vr.tickMs = 0;
  UnloadRuntime();
  g_vr.capture.Stop();
  g_vr.captureOnly = false;
  g_vr.testAway = false;
  g_vr.resting = false;  // #13 P1: drawn again (the desktop's, or VR's next time)
  g_vr.awayAt = g_vr.wokeAt = g_vr.drawnAt = g_vr.restAt = 0;
  UpdatePageVisible();
  WindowVrUse(-1);
  g_vr.serverPid = 0;
  g_vr.picture = 1.0;
  g_vr.pictureAt = 0;
  WindowSetPicture(1.0);  // next time from all of the pixels
  WindowVrChanged();  // FloatVR: the desktop window back on the screen
}

// Onto SteamVR. With it not running, OpenVR starts it (an overlay application).
bool Connect(std::wstring* error) {
  Disconnect();
  if (!g.hwnd) return *error = L"窓がありません", false;
  if (!LoadRuntime(error)) {
    UnloadRuntime();
    return false;
  }
  int32_t adapter = -1;
  g_vr.system->GetDXGIOutputInfo(&adapter);
  if (!g_vr.capture.Start(g.hwnd, adapter, error)) {
    UnloadRuntime();
    return false;
  }
  // The Discord window's overlays: keys of their own (both windows can be in VR), its own tab.
  // FloatVR (G-1) beside Float.exe: overlays of its own.
  const char* key = kVrEdition ? (g.discord ? "floatvr.discord" : "floatvr") : (g.discord ? "float.discord" : "float");
  const char* name = kVrEdition ? (g.discord ? "FloatVR Discord" : "FloatVR") : (g.discord ? "Float Discord" : "Float");
  auto keyOf = [key](const char* part) { return std::string(key) + "." + part; };
  if (g_vr.overlay->CreateOverlay(keyOf("window").c_str(), name, &g_vr.handle) != vr::VROverlayError_None) {
    *error = L"オーバーレイを作れません";
    Disconnect();
    return false;
  }
  TakeInput(g_vr.handle);
  // The handle that moves it (optional: without it the window stays where it is put).
  g_vr.dashOpen = g_vr.overlay->IsDashboardVisible();
  if (g_vr.overlay->CreateOverlay(keyOf("grab").c_str(), (std::string(name) + ": move").c_str(), &g_vr.grab) ==
      vr::VROverlayError_None) {
    g_vr.overlay->SetOverlayInputMethod(g_vr.grab, vr::VROverlayInputMethod_Mouse);
    g_vr.overlay->SetOverlayFlag(g_vr.grab, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);
    vr::HmdVector2_t scale{{(float)kBarW, (float)kBarH}};
    g_vr.overlay->SetOverlayMouseScale(g_vr.grab, &scale);
    DrawGrab();
  } else {
    g_vr.grab = vr::k_ulOverlayHandleInvalid;
  }
  // The card under the eyes: Discord's notifications (D-2), and the measurement's result (G-0) in both windows.
  if (g_vr.overlay->CreateOverlay(keyOf("toast").c_str(), (std::string(name) + ": notification").c_str(), &g_vr.toast) ==
      vr::VROverlayError_None) {
    g_vr.overlay->SetOverlayWidthInMeters(g_vr.toast, kToastWidthM);
    g_vr.overlay->SetOverlaySortOrder(g_vr.toast, 10);
  } else {
    g_vr.toast = vr::k_ulOverlayHandleInvalid;
  }
  ApplyLook();
  Place();
  g_vr.overlay->ShowOverlay(g_vr.handle);
  // The dashboard tab: where the laser always works (optional: Float runs without it).
  if (g_vr.overlay->CreateDashboardOverlay(keyOf("dashboard").c_str(), g.discord ? "Discord" : name, &g_vr.dash,
                                          &g_vr.thumb) ==
      vr::VROverlayError_None) {
    TakeInput(g_vr.dash);
    g_vr.overlay->SetOverlayWidthInMeters(g_vr.dash, (float)kDashWidthM);
    if (g_vr.thumb != vr::k_ulOverlayHandleInvalid) SetThumbnail(g_vr.thumb);
  } else {
    g_vr.dash = g_vr.thumb = vr::k_ulOverlayHandleInvalid;
  }
  Pace(kFastMs);  // VrTimer slows it down when nothing is on Float
  FindSteamVr(&g_vr.serverPid);
  WindowVrChanged();  // FloatVR: the desktop window off the screens
  YieldGpu();
  return true;
}

void Want() {
  g_vr.wanted = true;
  g_vr.quitPid = g_vr.failedPid = 0;
  if (g.hwnd) SetTimer(g.hwnd, kVrWatchTimer, kVrWatchMs, nullptr);
}

// Every few seconds while VR is on. SteamVR gone without a Quit (it crashed, or was
// ended from the task manager): off it. A vrserver.exe that is running and is not
// the one that said it is closing: onto it. SteamVR itself is never started here.
void Watch() {
  if (!g_vr.wanted || g_vr.captureOnly) return;
  DWORD pid = 0;
  if (!FindSteamVr(&pid)) return;  // can't tell: next time
  if (g_vr.overlay) {
    if (!g_vr.serverPid) g_vr.serverPid = pid;
    if (pid == g_vr.serverPid) {
      YieldGpu();  // a new GPU process, if Chromium started one again
      return;
    }
    Disconnect();
  }
  if (!pid) g_vr.quitPid = 0;  // the closing one is gone: the next one is welcome
  if (!pid || pid == g_vr.quitPid) return;
  if (pid == g_vr.failedPid && GetTickCount64() < g_vr.retryAt) return;
  std::wstring error;
  if (Connect(&error)) {
    g_vr.failedPid = 0;
  } else {  // e.g. still starting up: again in a while
    g_vr.failedPid = pid;
    g_vr.retryAt = GetTickCount64() + 15000;
  }
}

}  // namespace

bool VrActive() { return g_vr.overlay != nullptr || g_vr.captureOnly; }

bool VrNotify(ICoreWebView2Notification* n, const std::wstring& title, const std::wstring& body) {
  return ShowToast(n, title, body, GlancingHand() ? L"手首を見ると開きます" : L"");
}
bool VrWanted() { return g_vr.wanted || VrActive(); }

bool VrBenching() { return g_vr.benchAt != 0; }
bool VrGpuYielded() { DWORD p = BrowserGpuProcess(); return p && p == g_vr.yieldedGpu; }

static bool BenchStart(std::wstring* error, ULONGLONG leadMs, ULONGLONG phaseMs, ULONGLONG settleMs) {
  if (!g_vr.overlay && !g_vr.captureOnly) return *error = L"VR に表示していません", false;
  if (g_vr.benchAt) return true;
  for (vrbench::Phase& p : g_vr.bench) p = vrbench::Phase{};
  g_vr.benchFile.clear();
  g_vr.benchLeadMs = leadMs;
  g_vr.benchPhaseMs = phaseMs;
  g_vr.benchSettleMs = settleMs;
  g_vr.gpuCounters = GpuStatsOpen();
  g_vr.capture.MeasureDirty(true);  // #13 P2: how much of each frame changed
  g_vr.benchAt = GetTickCount64();
  g_vr.benchPhase = -1;
  ShowToast(nullptr, L"VR の負荷を計測します（1 分）",
            L"そのまま遊んでいてください。Float が 10 秒ごとに「表示・視界外・非表示」を切り替えます",
            g_vr.compositor ? L"" : L"SteamVR のフレーム時間は取れません（GPU とメモリだけ）", true, leadMs);
  return true;
}

bool VrBenchStart(std::wstring* error) { return BenchStart(error, 3000, 10000, 2000); }

void VrStop() {
  if (g.hwnd) KillTimer(g.hwnd, kVrWatchTimer);
  g_vr.wanted = false;
  Disconnect();
}

bool VrStart(std::wstring* error) {
  std::wstring dummy;
  if (!error) error = &dummy;
  VrStop();
  if (!Connect(error)) return false;
  Want();
  return true;
}

// VR on, without starting SteamVR: shown now if it is running, else once it is.
void VrWait() {
  VrStop();
  Want();
  Watch();
  WindowVrChanged();  // the title and the tray: waiting for SteamVR
}

// In front, in the room (off the hand, if it was on one).
void VrRecenter() {
  bool wasOnHand = g.cfg.vrAttach != 0;
  g.cfg.vrAttach = 0;
  g.cfg.vrPlace.clear();  // not where it was put: in front
  Place();
  ApplyLook();
  if (wasOnHand) {
    DrawBar();  // the hand button's name
    SetDashTexture();
  }
}

// The picture without the window's resize border: what WebView2 shows.
static vr::VRTextureBounds_t ContentBounds(SIZE tex) {
  vr::VRTextureBounds_t b{0, 0, 1, 1};
  RECT c = WebViewRect(), w{};
  GetClientRect(g.hwnd, &w);
  if (tex.cx > 0 && tex.cy > 0 && w.right > 0 && w.bottom > 0) {
    b.uMin = (float)c.left / w.right;
    b.vMin = (float)c.top / w.bottom;
    b.uMax = (float)c.right / w.right;
    b.vMax = (float)c.bottom / w.bottom;
  }
  return b;
}

static void FrameStep();
static void FitPicture();

bool VrTimer(UINT id) {
  if (id == kVrWatchTimer) {
    Watch();
    return true;
  }
  if (id != kVrTimer) return false;
  ++g_vr.tick;
  if (g_vr.system) {
    vr::VREvent_t e;
    while (g_vr.system && g_vr.system->PollNextEvent(&e, sizeof(e))) {
      // The hand's controller is there (again), or the hands were swapped: onto it.
      // Not found: it stays where it is (another device connecting does not move it).
      if (g.cfg.vrAttach && g_vr.overlay &&
          ((e.eventType == vr::VREvent_TrackedDeviceActivated && g_vr.onHand == vr::k_unTrackedDeviceIndexInvalid) ||
           e.eventType == vr::VREvent_TrackedDeviceRoleChanged))
        AttachToHand();
      if (e.eventType == vr::VREvent_TrackedDeviceDeactivated && e.trackedDeviceIndex == g_vr.onHand) {
        g_vr.onHand = vr::k_unTrackedDeviceIndexInvalid;
        PlaceInFront();  // its controller is gone: in front until it is back
      }
      if (e.eventType == vr::VREvent_TrackedDeviceDeactivated && e.trackedDeviceIndex == g_vr.holder) LetGo();
      if (e.eventType == vr::VREvent_TrackedDeviceActivated || e.eventType == vr::VREvent_TrackedDeviceRoleChanged)
        g_vr.tipDev[0] = g_vr.tipDev[1] = vr::k_unTrackedDeviceIndexInvalid;  // the tips again
      if (e.eventType == vr::VREvent_KeyboardOpened_Global)
        g_vr.keyboardUp = e.data.keyboard.overlayHandle == g_vr.handle || e.data.keyboard.overlayHandle == g_vr.dash;
      if (e.eventType == vr::VREvent_KeyboardClosed_Global) g_vr.keyboardUp = false;
      if (e.eventType == vr::VREvent_DashboardActivated || e.eventType == vr::VREvent_DashboardDeactivated)
        DashboardOpen(e.eventType == vr::VREvent_DashboardActivated);
      if (e.eventType == vr::VREvent_Quit) {  // SteamVR is closing: let it go, keep Float
        g_vr.system->AcknowledgeQuit_Exiting();
        // Back when it is started again, not onto this one while it closes (that would keep it).
        DWORD closing = g_vr.serverPid;
        if (!closing) FindSteamVr(&closing);
        Disconnect();
        g_vr.quitPid = closing;
        return true;
      }
      if (e.eventType == vr::VREvent_KeyboardDone) KeyboardDone(e);
    }
  }
  OverlayEvents(g_vr.handle);
  OverlayEvents(g_vr.dash);
  LongPress();
  GrabEvents();
  JapaneseStep();
  GlanceHand();
  ToastStep();
  BenchStep();
  AimLaser();
  RestStep();
  PaceCapture();
  if (g_vr.overlay && g.cfg.opacity != g_vr.alphaOpacity) ApplyLook();  // Ctrl+Up / Down
  FitPicture();
  FrameStep();  // a frame kept while nobody saw it, now seen; every frame if FrameArrived is not there
  // The pace: fast while the laser, the dashboard, the keyboard or a hold is on Float.
  ULONGLONG now = GetTickCount64();
  bool busy = !g_vr.capture.Signaled() || g_vr.dashOpen || g_vr.laser || g_vr.press.down || g_vr.keyboardUp ||
              g_vr.holder != vr::k_unTrackedDeviceIndexInvalid || (g_vr.mouseTick && now - g_vr.mouseTick < 1500);
  Pace(busy ? kFastMs : kSlowMs);
  return true;
}

// FrameArrived's message (WM_APP_VRFRAME): the window's new frame to SteamVR.
void VrFrame() {
  g_vr.capture.Taken();
  ++g_vr.tick;  // poses of now, not of the last tick
  FrameStep();
}

// Milliseconds, finer than GetTickCount64's 16 ms.
static double NowMs() {
  static LARGE_INTEGER f{};
  if (!f.QuadPart) QueryPerformanceFrequency(&f);
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

// G-4, FloatVR: at most VrMaxFps new pictures a second (a 60 fps video: every
// other frame); the newest frame waits, kept, until it is due (the next frame
// or the VR timer). Each one not sent is a GPU copy here and one in SteamVR less.
static bool CopyDue() {
  if (!kVrEdition || g.cfg.vrMaxFps <= 0) return true;
  return NowMs() >= g_vr.copyDueAt - 2.0;  // 2 ms early: frames come a little uneven
}

// Sent: the next is due one interval after this one was due, not after it was
// sent. Frames come on the desktop's refresh, often a little after the due
// time (144 Hz: one 27.8 ms after the last); counted from the send, each such
// delay would add up (20-odd a second for 30). Never sooner than half an
// interval after this one; after a pause (nothing to send), a new beat.
static void CopySent() {
  if (!kVrEdition || g.cfg.vrMaxFps <= 0) return;
  double now = NowMs(), t = 1000.0 / g.cfg.vrMaxFps;
  g_vr.copyDueAt = now - g_vr.copyDueAt > t ? now + t : std::max(g_vr.copyDueAt + t, now + t / 2);
}

// G-2, FloatVR off the screens: the page drawn with as many pixels as the
// headset shows of it (VrPixelDensity: their share of the game's own density),
// worked out once a second from how big the window looks: its width over its
// distance from the head (WindowDistance).
static void FitPicture() {
  if (!kVrEdition || !g_vr.system || !g_vr.overlay || g_vr.handle == vr::k_ulOverlayHandleInvalid) return;
  if (g_vr.resting) return;  // #13 P1: not drawn now; from when it is
  ULONGLONG now = GetTickCount64();
  if (g_vr.pictureAt && now - g_vr.pictureAt < 1000) return;
  g_vr.pictureAt = now;
  double k = 1.0;
  int pageW = WindowDeskPageWidth();
  if (g.cfg.vrPixelDensity > 0 && pageW > 0) {
    uint32_t rw = 0, rh = 0;
    g_vr.system->GetRecommendedRenderTargetSize(&rw, &rh);
    float l = 0, r = 0, t = 0, b = 0;
    g_vr.system->GetProjectionRaw(vr::Eye_Left, &l, &r, &t, &b);
    k = vrpose::PictureScale(std::max(0.05, ActiveWidth() / 100.0), WindowDistance(), rw, l, r,
                             g.cfg.vrPixelDensity / 100.0, pageW, g_vr.picture, 320.0 / pageW);
  }
  if (k != g_vr.picture) {
    g_vr.picture = k;
    WindowSetPicture(k);
  }
}

// A new frame of the window, if there is one. V-4: nobody sees it (out of the
// headset's sight, the tab closed): no copy, no texture to SteamVR; it is kept.
static void FrameStep() {
  if (!g_vr.capture.Pending()) return;
  if (ID3D11Texture2D* tex = g_vr.capture.Next((g_vr.dashShown || InSight()) && CopyDue() && !PictureStale())) {
    CopySent();
    if (g_vr.overlay && g_vr.handle != vr::k_ulOverlayHandleInvalid) {
      vr::VRTextureBounds_t b = ContentBounds(g_vr.capture.TextureSize());
      vr::Texture_t t{tex, vr::TextureType_DirectX, vr::ColorSpace_Auto};
      RECT c = WebViewRect();
      SIZE page{c.right - c.left, c.bottom - c.top};
      if (page.cx != g_vr.mouseScale.cx || page.cy != g_vr.mouseScale.cy) {
        g_vr.mouseScale = page;
        vr::HmdVector2_t scale{{(float)page.cx, (float)page.cy}};
        g_vr.overlay->SetOverlayMouseScale(g_vr.handle, &scale);
        PlaceGrab();  // the window's height changed: the handle stays just under it
      }
      g_vr.overlay->SetOverlayTextureBounds(g_vr.handle, &b);
      g_vr.overlay->SetOverlayTexture(g_vr.handle, &t);
      ++g_vr.sent;
    }
#ifdef FLOAT_SELFTEST
    if (g_vr.testWokeFrom) {  // #13 P1: the first picture after resting
      RECT c = WebViewRect();  // the middle of the page
      g_vr.testWokePixel = g_vr.capture.Pixel((UINT)(c.left + c.right) / 2, (UINT)(c.top + c.bottom) / 2);
      g_vr.testWokeMs = (long)(GetTickCount64() - g_vr.testWokeFrom);
      g_vr.testWokeFrom = 0;
    }
#endif
    if (g_vr.dashShown) ShowDash();  // the tab: only while it is open
  }
}

// Self-test: the capture alone (CI has no SteamVR).
bool VrCaptureTestStart(std::wstring* error) {
  VrStop();
  if (!g_vr.capture.Start(g.hwnd, -1, error)) return false;
  g_vr.captureOnly = true;
  WindowVrChanged();
  YieldGpu();
  Pace(g_vr.capture.Signaled() ? kSlowMs : kFastMs);
  return true;
}

void VrTestAway(bool away) { g_vr.testAway = away; }

void VrTestCounts(unsigned* arrived, unsigned* copied) {
  *arrived = g_vr.capture.Arrived();
  *copied = g_vr.capture.Frames();
}

#ifdef FLOAT_SELFTEST
long VrTestWoke(DWORD* pixel, bool* drawn) {
  *pixel = g_vr.testWokePixel;
  *drawn = g_vr.testWokeDrawn;
  return g_vr.testWokeMs;
}
#endif

bool VrPageResting() { return g_vr.benchOff || g_vr.resting; }

void VrTestRestRelease(unsigned ms) { g_vr.releaseMs = ms ? ms : 60000; }

std::wstring VrTestCapture() {
  wchar_t b[160];
  std::swprintf(b, 160, L"{\"paused\": %ls, \"interval\": %ls, \"intervalMs\": %.1f}",
                g_vr.capture.Paused() ? L"true" : L"false", g_vr.capture.IntervalSupported() ? L"true" : L"false",
                g_vr.capture.IntervalMs());
  return b;
}

void VrPageDrawn() {
  if (g_vr.wokeAt && !g_vr.drawnAt) g_vr.drawnAt = GetTickCount64();
}

bool VrTestBench(std::wstring* error) { return BenchStart(error, 300, 3000, 800); }
const vrbench::Phase* VrTestBenchPhases() { return g_vr.bench; }
std::wstring VrTestBenchFile() { return g_vr.benchFile; }

// Self-test: the Japanese IME asked for a reading; the answer by VrTestKanjiResult.
static std::vector<std::wstring> g_testKanji;
static bool g_testKanjiDone = false;
void VrTestKanjiStart(const std::wstring& reading) {
  g_testKanji.clear();
  g_testKanjiDone = !kanji::Start(reading, 6);
}
std::wstring VrTestKanjiResult() {
  if (!g_testKanjiDone) g_testKanjiDone = kanji::Poll(&g_testKanji);
  std::wstring list;
  for (const auto& s : g_testKanji) list += (list.empty() ? L"" : L",") + JsonQuote(s);
  return L"{\"status\":" + JsonQuote(kanji::Status()) + L",\"answered\":" + (g_testKanjiDone ? L"true" : L"false") +
         L",\"candidates\":[" + list + L"]}";
}

bool VrRightClicked() { return g_vr.rightTick && GetTickCount64() - g_vr.rightTick < 1000; }

// #8 / #9: a long press the page has no menu of its own for: Float's menu in
// VR, where the trigger was pulled (the tab's toolbar, or under the window).
void VrShowMenu() {
  if (!g_vr.overlay) return;
  if (g_vr.pressOn != vr::k_ulOverlayHandleInvalid && g_vr.pressOn == g_vr.dash) {
    if (g_vr.dashMenu) return;
    g_vr.dashMenu = true;
    g_vr.dashPage = 0;
    DrawBar();
    SetDashTexture();
  } else {
    SetMenu(true);
  }
}

std::wstring VrTestMenu(int use) {
  std::vector<MenuItem> items = MenuItems();
  if (use >= 0 && use < (int)items.size()) {
    UseMenuItem(items[use]);
    items = MenuItems();  // as it is after
  }
  std::wstring list;
  for (const MenuItem& it : items) list += (list.empty() ? L"" : L"|") + it.name + (it.enabled ? L"" : L"-");
  return list;
}

bool VrTestPointer(UINT type, float x, float y, float scrollY) {
  LongPress();  // as the VR timer would have, before this event
  if (type != vr::VREvent_ScrollDiscrete) PointAt(x, y);
  return Pointer(type, vr::VRMouseButton_Left, scrollY);
}

// A text field clicked (float.js): "1:text" one line, "0:text" more. SteamVR's
// keyboard opens if the laser clicked it, not the desktop's mouse.
void VrBenchVideo(const std::wstring& m) {
  if (!g_vr.benchAt || !g_vr.benchSettled) return;
  vrbench::VideoRead r;
  if (!vrbench::ParseVideo(m, &r)) return;
  r.at = GetTickCount64();
  g_vr.bench[BenchState()].video.Read(r);
}

void VrOnEdit(const std::wstring& m) {
  if (m.size() < 2 || m[1] != L':' || !g_vr.pressTick || GetTickCount64() - g_vr.pressTick > 2000) return;
  g_vr.pressTick = 0;
  ShowKeyboard(kKeyEdit, m.substr(2), m[0] == L'1');
}

// Self-test: what the keyboard was opened for, then its Done with this text.
std::wstring VrTestKeyboard(const std::wstring& text) {
  std::wstring was = g_vr.keyboard == kKeyEdit ? (g_vr.editSingle ? L"edit:1:" : L"edit:0:") + g_vr.keyboardText : L"none";
  uint64_t what = g_vr.keyboard;
  g_vr.keyboard = kKeyNone;
  KeyboardText(what, text);
  return was;
}

// Self-test: the notification's picture (D-2), as SteamVR would get it.
std::vector<uint8_t> VrTestToast(const std::wstring& title, const std::wstring& body, const std::wstring& hint,
                                 int* w, int* h) {
  *w = kToastW;
  return ToastPixels(title, body, hint, h);
}

std::wstring VrCaptureTestResult() {
  SIZE s = g_vr.capture.TextureSize();
  RECT r{};
  GetWindowRect(g.hwnd, &r);
  // The middle of the page: its alpha is what SteamVR blends with (0 would be see-through).
  RECT c = WebViewRect();
  DWORD px = g_vr.capture.Pixel((UINT)(c.left + c.right) / 2, (UINT)(c.top + c.bottom) / 2);
  wchar_t b[256];
  // signals: FrameArrived's messages (0 with frames: polled, the timer fast).
  wsprintfW(b, L"{\"frames\":%u,\"signals\":%u,\"texture\":[%ld,%ld],\"window\":[%ld,%ld],\"center\":\"%08lx\"}",
            g_vr.capture.Frames(), g_vr.capture.Signals(), s.cx, s.cy, r.right - r.left, r.bottom - r.top,
            (unsigned long)px);
  return b;
}

#else  // no FLOAT_VR (ARM64, or built without it)

bool VrActive() { return false; }
bool VrWanted() { return false; }
bool VrNotify(ICoreWebView2Notification*, const std::wstring&, const std::wstring&) { return false; }
bool VrBenching() { return false; }
bool VrGpuYielded() { return false; }
bool VrBenchStart(std::wstring* error) {
  *error = L"この版は VR に対応していません";
  return false;
}
void VrWait() {}
bool VrStart(std::wstring* error) {
  if (error) *error = L"この版は VR に対応していません（x64 版を使ってください）";
  return false;
}
void VrStop() {}
void VrRecenter() {}
bool VrTimer(UINT) { return false; }
void VrFrame() {}
bool VrCaptureTestStart(std::wstring* error) {
  if (error) *error = L"no VR in this build";
  return false;
}
std::wstring VrCaptureTestResult() { return L"null"; }
void VrTestAway(bool) {}
void VrTestCounts(unsigned* arrived, unsigned* copied) { *arrived = *copied = 0; }
#ifdef FLOAT_SELFTEST
long VrTestWoke(DWORD* pixel, bool* drawn) {
  *pixel = 0;
  *drawn = false;
  return -1;
}
#endif
bool VrPageResting() { return false; }
void VrPageDrawn() {}
void VrTestRestRelease(unsigned) {}
std::wstring VrTestCapture() { return L"null"; }
bool VrTestBench(std::wstring* error) {
  if (error) *error = L"no VR in this build";
  return false;
}
const vrbench::Phase* VrTestBenchPhases() { return nullptr; }
std::wstring VrTestBenchFile() { return L""; }
void VrTestKanjiStart(const std::wstring&) {}
std::wstring VrTestKanjiResult() { return L"{\"status\":\"not built with FLOAT_VR\"}"; }
bool VrTestPointer(UINT, float, float, float) { return false; }
bool VrRightClicked() { return false; }
void VrShowMenu() {}
std::wstring VrTestMenu(int) { return L""; }
void VrOnEdit(const std::wstring&) {}
void VrBenchVideo(const std::wstring&) {}
std::wstring VrTestKeyboard(const std::wstring&) { return L"not built with FLOAT_VR"; }
std::vector<uint8_t> VrTestToast(const std::wstring&, const std::wstring&, const std::wstring&, int* w, int* h) {
  *w = *h = 0;
  return {};
}

#endif
