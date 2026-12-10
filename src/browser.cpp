// WebView2 setup and events.
#include "app.h"

#include <psapi.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <cwchar>
#include "discord.h"
#include "vr_bench.h"
#include "resource.h"
#include "version.h"

namespace {

// Autoplay without a click and no out-of-process Edge UI for a player.
const wchar_t kBaseArgs[] =
    L"--autoplay-policy=no-user-gesture-required "
    L"--disable-features=msWebOOUI,msPdfOOUI";

// MemorySaver=1 (default): fewer WebView2 helper processes. Each process
// costs its own copy of the runtime's code pages and heaps, so running the
// network and audio work inside the browser process saves more memory than
// any cache setting. V8 optimize-for-size: smaller JS heaps (Niconico:
// -40 MB committed, no CPU cost measured). Values chosen by measurement
// (tests/memory).
// The GPU process stays separate: with --in-process-gpu the D3D11 video
// decoder runs in the browser process, and trimming that process's working
// set (TrimInFit) stalled hardware-decoded playback on real machines
// (Niconico: DECODER_UNDERFLOW a few seconds after fit). Keeping it out of
// process costs only ~10 MB there.
const wchar_t kSaverArgs[] =
    L"--js-flags=--optimize-for-size "
    L"--enable-features=NetworkServiceInProcess2 "
    L"--disable-features=AudioServiceOutOfProcess,BackForwardCache,SpareRendererForSitePerProcess";
// The video and Discord windows share one WebView2 process and must launch it
// with identical arguments. Either window can enter VR while covered by a game.
#ifdef FLOAT_VR
const wchar_t kVrArgs[] = L"--disable-features=CalculateNativeWinOcclusion";
#else
const wchar_t kVrArgs[] = L"";
#endif
// FloatVR (#13 P1): a page rests out of sight (WebView2 hidden), maybe for long.
// After 5 min hidden, Chromium wakes a silent page's timers once a minute: the
// Discord window would miss its connection's heartbeat (about every 41 s).
// FloatVR has its own WebView2 data, so Float.exe's arguments are not affected.
#ifdef FLOAT_VR_EDITION
const wchar_t kVrEditionArgs[] = L"--disable-features=IntensiveWakeUpThrottling";
#else
const wchar_t kVrEditionArgs[] = L"";
#endif

// Any Evergreen runtime from the first stable release on is accepted; newer
// APIs are probed with QueryInterface and skipped when missing.
const wchar_t kMinRuntime[] = L"86.0.616.0";

class EnvOptions final : public ICoreWebView2EnvironmentOptions {
 public:
  explicit EnvOptions(std::wstring args) : args_(std::move(args)) {}
  virtual ~EnvOptions() = default;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ICoreWebView2EnvironmentOptions))) {
      *out = static_cast<ICoreWebView2EnvironmentOptions*>(this);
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

  HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* v) override { return Dup(args_, v); }
  HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR v) override { args_ = v ? v : L""; return S_OK; }
  HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* v) override { return Dup(lang_, v); }
  HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR v) override { lang_ = v ? v : L""; return S_OK; }
  HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* v) override { return Dup(ver_, v); }
  HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR v) override { ver_ = v ? v : L""; return S_OK; }
  HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* v) override {
    if (!v) return E_POINTER;
    *v = FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return S_OK; }

 private:
  static HRESULT Dup(const std::wstring& s, LPWSTR* out) {
    if (!out) return E_POINTER;
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (!*out) return E_OUTOFMEMORY;
    memcpy(*out, s.c_str(), bytes);
    return S_OK;
  }
  LONG ref_ = 1;
  std::wstring args_, lang_, ver_ = kMinRuntime;
};

using CreateEnvFn = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                             ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

HRESULT CreateEnvironment(PCWSTR dataDir, ICoreWebView2EnvironmentOptions* opts,
                          ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* done) {
#ifdef FLOAT_STATIC_LOADER
  return CreateCoreWebView2EnvironmentWithOptions(nullptr, dataDir, opts, done);
#else
  static CreateEnvFn fn = nullptr;
  if (!fn) {
    // Only from our own folder, never from the search path.
    std::wstring dll = ExeDir() + L"\\WebView2Loader.dll";
    HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    fn = reinterpret_cast<CreateEnvFn>(
        reinterpret_cast<void*>(GetProcAddress(m, "CreateCoreWebView2EnvironmentWithOptions")));
    if (!fn) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
  }
  return fn(nullptr, dataDir, opts, done);
#endif
}

bool IsWebUrl(const std::wstring& u) {
  return StartsWithI(u, L"http://") || StartsWithI(u, L"https://");
}

std::wstring JsString(const std::wstring& s) {
  std::wstring o = L"\"";
  for (wchar_t c : s) {
    switch (c) {
      case L'"': o += L"\\\""; break;
      case L'\\': o += L"\\\\"; break;
      case L'\n': o += L"\\n"; break;
      case L'\r': o += L"\\r"; break;
      case L'<': o += L"\\u003c"; break;
      default:
        if (c < 0x20) {
          wchar_t b[8];
          wsprintfW(b, L"\\u%04x", (unsigned)c);
          o += b;
        } else {
          o += c;
        }
    }
  }
  return o + L"\"";
}

void Replace(std::wstring& s, const wchar_t* key, const std::wstring& value) {
  size_t n = wcslen(key);
  for (size_t p = s.find(key); p != std::wstring::npos; p = s.find(key, p + value.size()))
    s.replace(p, n, value);
}

UINT64 committedNavigation = 0;
UINT64 lightHomeNavigation = 0;
std::wstring lightHomeRetryUrl;
int lightHomeReloads = 0;  // self-test: how often a 404 sent the light page back
UINT32 fitSequence = 0;
UINT32 activeFitRequest = 0;

void RequestFit() {
  if (!g.wv) return;
  if (++fitSequence == 0) ++fitSequence;
  activeFitRequest = fitSequence;
  const auto script = L"window.__float&&__float.fit(true,true,'" + std::to_wstring(activeFitRequest) + L"')";
  RunScript(script.c_str());
}

unsigned ReadDimension(const wchar_t*& p) {
  unsigned value = 0;
  for (int i = 0; i < 5 && *p >= L'0' && *p <= L'9'; ++i) {
    value = value * 10 + (*p++ - L'0');
  }
  return value;
}

// ---- YouTube: videos play in Float's player page (player.html) ----------------
// A YouTube video URL is sent to https://float.example/watch?v=ID instead of
// the watch page, unless the user asked for the watch page of that video (menu,
// or the player refused the embed). Back / forward keep whatever is in history.
std::wstring pendingNavigation;  // queued from an event handler
std::wstring watchPageVideo;     // the video whose watch page the user asked for

bool WantsPlayer(const std::wstring& url, YouTubeRef* ref) {
  return g.cfg.youtubePlayer && !IsPlayerUrl(url) && ParseYouTube(url, ref) &&
         (ref->id.empty() ? ref->list : ref->id) != watchPageVideo;
}

void QueueNavigation(const std::wstring& url) {
  pendingNavigation = url;
  PostMessageW(g.hwnd, WM_APP_CMD, IDM_NAV_PENDING, 0);
}

// BlockAds: ad serving, ad measurement and tracking pings (YouTube and the
// Google ad hosts it uses) get an empty answer without leaving the machine.
// Only these exact endpoints: playback, history and sign-in requests pass.
// WebView2 matches the patterns in the browser process, so other requests
// never reach Float.
const wchar_t* const kBlocked[] = {
    L"*://*.doubleclick.net/*",
    L"*://*.googlesyndication.com/*",
    L"*://*.googleadservices.com/*",
    L"*://*.google-analytics.com/*",
    L"*://*.googletagservices.com/*",
    L"*://www.youtube.com/pagead/*",
    L"*://www.youtube.com/api/stats/ads*",
    L"*://www.youtube.com/api/stats/atr*",
    L"*://www.youtube.com/ptracking*",
    L"*://www.youtube.com/youtubei/v1/log_event*",
    L"*://www.youtube.com/generate_204*",
    L"*://www.youtube.com/csi_204*",
    L"*://play.google.com/log*",
};

void AddRequestFilter(const wchar_t* pattern) {
  // Requests from iframes (the embedded player) need the newer API.
  if (auto w22 = g.wv.As<ICoreWebView2_22>()) {
    if (SUCCEEDED(w22->AddWebResourceRequestedFilterWithRequestSourceKinds(
            pattern, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
            COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)))
      return;
  }
  g.wv->AddWebResourceRequestedFilter(pattern, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
}

ComPtr<ICoreWebView2WebResourceResponse> EmptyResponse() {
  ComPtr<ICoreWebView2WebResourceResponse> r;
  if (g.env) g.env->CreateWebResourceResponse(nullptr, 204, L"No Content", L"", r.Put());
  return r;
}

bool IsLocalPage(const std::wstring& uri, const wchar_t* prefix, const wchar_t* page) {
  const std::wstring path = std::wstring(prefix) + page;
  return StartsWithI(uri, path.c_str()) &&
         (uri.size() == path.size() || uri[path.size()] == L'?' || uri[path.size()] == L'#');
}

bool RecoverLightHome(ICoreWebView2* w, ICoreWebView2NavigationCompletedEventArgs* a,
                      UINT64 navigation) {
  if (navigation != lightHomeNavigation || !IsLocalPage(g.url, kLightPrefix, L"home")) return false;
  ComPtr<ICoreWebView2NavigationCompletedEventArgs2> a2;
  int status = 0;
  if (FAILED(a->QueryInterface(IID_PPV_ARGS(a2.Put()))) || FAILED(a2->get_HttpStatusCode(&status)))
    return false;
  if (status >= 200 && status < 300) lightHomeRetryUrl.clear();
  if (status != 404 || lightHomeRetryUrl == g.url) return false;
  // YouTube's 404, not Float's page: in profiles where YouTube's service worker
  // was registered, it answers the navigation itself (see StartWithoutYouTubeWorker).
  // A hard reload goes around the worker. Kept as a fallback.
  lightHomeRetryUrl = g.url;
  ++lightHomeReloads;
  return SUCCEEDED(w->CallDevToolsProtocolMethod(
      L"Page.reload", L"{\"ignoreCache\":true}",
      Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
          [](HRESULT, LPCWSTR) -> HRESULT { return S_OK; }).Get()));
}

// Float's own pages: the player (float.example/watch) and the light YouTube
// home (www.youtube.com/_float/home). Anything else under their prefixes: 404.
ComPtr<ICoreWebView2WebResourceResponse> PageResponse(const std::wstring& uri) {
  ComPtr<ICoreWebView2WebResourceResponse> r;
  if (!g.env) return r;
  int res = IsLocalPage(uri, kPlayerPrefix, L"watch") ? IDR_PLAYER_HTML
          : IsLocalPage(uri, kLightPrefix, L"home") ? IDR_YTHOME_HTML : 0;
#ifdef FLOAT_SELFTEST
  if (res == IDR_YTHOME_HTML && SelfTestLightHome404()) res = 0;
#endif
  bool page = res != 0;
  std::string body;
#ifdef FLOAT_SELFTEST
  if (IsLocalPage(uri, kPlayerPrefix, L"selftest")) {  // a plain https page: the security tests
    body = SelfTestSecurityPage();
    page = true;
  }
  if (g.discord && IsLocalPage(uri, discord::kTestPage, L"")) {  // the Discord window's tests (D-2)
    body = "<!doctype html><meta charset=utf-8><title>Float Discord test</title><body style=background:#313338>";
    page = true;
  }
#endif
  if (res) {
    std::wstring html = LoadTextResource(res);
    int n = WideCharToMultiByte(CP_UTF8, 0, html.c_str(), (int)html.size(), nullptr, 0, nullptr, nullptr);
    body.resize(n);
    WideCharToMultiByte(CP_UTF8, 0, html.c_str(), (int)html.size(), &body[0], n, nullptr, nullptr);
  }
  IStream* stream = SHCreateMemStream(reinterpret_cast<const BYTE*>(body.data()), (UINT)body.size());
  g.env->CreateWebResourceResponse(
      stream, page ? 200 : 404, page ? L"OK" : L"Not Found",
      L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store", r.Put());
  if (stream) stream->Release();
  return r;
}

// TrimAfterLoad: once a page has loaded, its processes keep hundreds of MB of
// working set they touched while loading (YouTube search: ~650 MB). 10 s
// later (restarted by every navigation) the process tree is trimmed. Pages
// still in use are soft-faulted back from the standby list as they are touched.
void ScheduleSettledTrim() {
  if (g.hwnd && g.cfg.trimAfterLoad) SetTimer(g.hwnd, kSettleTimer, 10000, nullptr);
}

// The embedded player refused the video: its watch page takes the player
// page's place in history (#10), so Back goes to the page before it and not
// to the player, which would fail and open the watch page again.
void LeavePlayer() {
  YouTubeRef ref;
  if (!g.wv || !IsPlayerUrl(g.url) || !ParseYouTube(g.url, &ref)) return;
  watchPageVideo = ref.id.empty() ? ref.list : ref.id;
  RunScript((L"location.replace(" + JsString(WatchUrl(ref)) + L")").c_str());
}

// Gesture messages need physical input. Fit messages belong to a request
// started by Float for the current document.
void OnWebMessage(const std::wstring& m) {
  if (m.compare(0, 8, L"yt:watch") == 0) {  // the embedded player refused this video
#ifdef FLOAT_SELFTEST
    SelfTestOnMessage(m);
#endif
    LeavePlayer();
    return;
  }
  if (m == L"vdrawn") {  // #13 P1: drawn again after resting in VR
    VrPageDrawn();
    return;
  }
  if (m.compare(0, 7, L"vstats:") == 0) {  // #13: the video's progress, while the VR load is measured
#ifdef FLOAT_SELFTEST
    SelfTestOnMessage(m);
#endif
    VrBenchVideo(m.substr(7));
    return;
  }
  if (m.compare(0, 5, L"edit:") == 0) {  // a text field clicked: SteamVR's keyboard, if the laser did it
#ifdef FLOAT_SELFTEST
    SelfTestOnMessage(m);
#endif
    VrOnEdit(m.substr(5));
    return;
  }
  if (m == L"drag" || m == L"grow" || m == L"shrink" || m == L"menu") {
    POINT pt{};
    if (!GetCursorPos(&pt) || GetAncestor(WindowFromPoint(pt), GA_ROOT) != g.hwnd) return;
    if (m == L"drag") {
      if (g.fullscreen || GetAsyncKeyState(VK_LBUTTON) >= 0 || GetAsyncKeyState(VK_MENU) >= 0) return;
      ReleaseCapture();
      PostMessageW(g.hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
    } else if (m == L"menu") {
      if (GetAsyncKeyState(VK_SHIFT) >= 0) return;
      PostMessageW(g.hwnd, WM_APP_MENU, 0, 0);
    } else if (GetAsyncKeyState(VK_MENU) < 0) {
      PostMessageW(g.hwnd, WM_APP_CMD, m == L"grow" ? IDM_GROW : IDM_SHRINK, 0);
    }
    return;
  }
  if (!g.fit || !activeFitRequest) return;
  const auto prefix = std::to_wstring(activeFitRequest) + L":";
  if (m.compare(0, prefix.size(), prefix) != 0) return;
  const auto status = m.substr(prefix.size());
  if (status == L"fit:1") {
    // A replacement player can report fit again under the same request.
    // Let it finish loading, then trim the working set for the new player.
    OnFitShown(true);
  } else if (status == L"fit:0") {
    activeFitRequest = 0;
    g.fit = false;
    OnFitShown(false);
  } else if (g.fitShown && status.compare(0, 7, L"aspect:") == 0) {
    const wchar_t* p = status.c_str() + 7;
    const auto w = ReadDimension(p);
    if (!w || *p++ != L':') return;
    const auto h = ReadDimension(p);
    if (!h || *p) return;
    const double aspect = (double)w / h;
    if (!(aspect > 0.2 && aspect < 5.0)) return;
    g.aspect = aspect;
#ifdef FLOAT_SELFTEST
    SelfTestOnMessage(status);
#endif
    PostMessageW(g.hwnd, WM_APP_CMD, IDM_APPLY_ASPECT, 0);
  }
}

// YouTube's service worker (registered in profiles that opened YouTube's own
// pages: the general 1.x build, `float=off`, older builds) answers navigations
// under www.youtube.com itself, Float's light pages included, with YouTube's
// 404. Float needs nothing from it (no notifications, no offline pages) and
// it is one more worker to start for each YouTube page: its registration and
// caches are removed before the first navigation (cookies stay: sign-in is
// kept), and YouTube's pages cannot register it again (kNoServiceWorker).
const wchar_t kNoServiceWorker[] =
    L"if(location.hostname==='www.youtube.com'&&window.ServiceWorkerContainer)try{"
    L"Object.defineProperty(ServiceWorkerContainer.prototype,'register',{value:function(){"
    L"return Promise.reject(new DOMException('Float: no service worker','NotSupportedError'))}})}catch(e){}";
std::wstring noServiceWorkerScript;  // its id, for the self-test

void StartNavigation();

void StartWithoutYouTubeWorker() {
  ClearYouTubeWorker(StartNavigation);
}

void InitialNavigation() {
  if (g.discord) StartNavigation();  // its own profile: no YouTube there
  else StartWithoutYouTubeWorker();
}

void StartNavigation() {
  if (!g.wv) return;
#ifdef FLOAT_SELFTEST
  if (!g.selftestDir.empty()) {
    SelfTestStart();
    return;
  }
#endif
  if (!g.url.empty() && g.url != L"about:blank") {  // recreated after a crash
    g.wv->Navigate(g.url.c_str());
  } else if (g.discord) {  // where it was (a channel), else the DMs
    g.wv->Navigate(g.cfg.restoreLastUrl && discord::IsDiscordPage(g.cfg.lastUrl) ? g.cfg.lastUrl.c_str()
                                                                                    : discord::kHome);
  } else if (!g.startUrl.empty()) {
    Navigate(g.startUrl);
  } else if (g.cfg.restoreLastUrl && IsWebUrl(g.cfg.lastUrl)) {
    g.wv->Navigate(g.cfg.lastUrl.c_str());
  } else {
    NavigateHome();
  }
  if (g.startFit) g.fit = true;  // applied when the page has loaded
  // --vr starts SteamVR; VrOverlay=1 (VR on when Float was last closed) waits for it.
  if (g.startVr || g.cfg.vrOverlay) PostMessageW(g.hwnd, WM_APP_CMD, g.startVr ? IDM_VR_START : IDM_VR_WAIT, 0);
  if (g.cfg.updateCheck && !g.discord) UpdateCheckStart(5000);  // only here: once per start, the main window
}

void OnControllerCreated(ICoreWebView2Controller* c) {
  if (!g.hwnd) {  // window closed while we were starting
    c->Close();
    return;
  }
  g.ctrl = ComPtr<ICoreWebView2Controller>::Ref(c);
  g.ctrl->get_CoreWebView2(g.wv.Put());
  if (!g.wv) return;

  if (auto c2 = g.ctrl.As<ICoreWebView2Controller2>()) {
    COREWEBVIEW2_COLOR black{255, 0, 0, 0};
    c2->put_DefaultBackgroundColor(black);
  }
  if (auto c4 = g.ctrl.As<ICoreWebView2Controller4>()) c4->put_AllowExternalDrop(TRUE);

  ComPtr<ICoreWebView2Settings> s;
  g.wv->get_Settings(s.Put());
  if (s) {
    s->put_IsStatusBarEnabled(FALSE);
    s->put_AreDevToolsEnabled(g.cfg.devTools);
    s->put_IsZoomControlEnabled(TRUE);
    s->put_IsBuiltInErrorPageEnabled(TRUE);
    s->put_IsWebMessageEnabled(TRUE);
    if (auto s4 = s.As<ICoreWebView2Settings4>()) {
      s4->put_IsPasswordAutosaveEnabled(FALSE);
      s4->put_IsGeneralAutofillEnabled(FALSE);
    }
    if (auto s6 = s.As<ICoreWebView2Settings6>()) s6->put_IsSwipeNavigationEnabled(FALSE);
  }
  if (auto w13 = g.wv.As<ICoreWebView2_13>()) {
    ComPtr<ICoreWebView2Profile> p;
    if (SUCCEEDED(w13->get_Profile(p.Put())) && p) {
      p->put_PreferredColorScheme(COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK);
      // Strict: Edge's own tracker list also keeps most ad/analytics frames
      // (each a renderer process of its own) from loading.
      // The Discord window (its own profile): balanced, so that nothing its login needs is held back.
      if (auto p3 = p.As<ICoreWebView2Profile3>())
        p3->put_PreferredTrackingPreventionLevel(g.cfg.strictTracking && !g.discord
                                                     ? COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_STRICT
                                                     : COREWEBVIEW2_TRACKING_PREVENTION_LEVEL_BALANCED);
    }
  }
  if (g.muted) SetMuted(true);

  std::wstring js = LoadTextResource(IDR_FLOAT_JS);
  if (g.cfg.hwDecodeOnly) Replace(js, L"/*{{HWONLY}}*/false", L"true");
  Replace(js, L"/*{{AHEAD}}*/0", std::to_wstring(g.cfg.bufferAhead));
  Replace(js, L"/*{{MAXH}}*/0", std::to_wstring(g.cfg.maxVideoHeight));
  if (g.cfg.throttleInFit) Replace(js, L"/*{{THROTTLE}}*/false", L"true");
  if (g.cfg.youtubeClean && !g.discord) Replace(js, L"/*{{YTCLEAN}}*/false", L"true");
  if (g.discord) Replace(js, L"/*{{CHAT}}*/false", L"true");  // the message box: Enter sends
  g.wv->AddScriptToExecuteOnDocumentCreated(js.c_str(), nullptr);
  noServiceWorkerScript.clear();  // a new WebView2 (after a crash): add it again
  if (!g.discord) BlockYouTubeWorker(true);

  EventRegistrationToken t;
  if (g.discord) {
    // Discord's own usage analytics, metrics and error reports: answered here (BlockAds).
    if (g.cfg.blockAds)
      for (const wchar_t* p : discord::kBlocked) AddRequestFilter(p);
    // Fewer animations: Discord follows the system's "reduce motion" by default.
    g.wv->CallDevToolsProtocolMethod(L"Emulation.setEmulatedMedia",
                                     L"{\"features\":[{\"name\":\"prefers-reduced-motion\",\"value\":\"reduce\"}]}",
                                     nullptr);
    // D-2: its DMs and mentions as notifications, allowed before it asks (no banner
    // asking for them); in VR they are shown there (NotificationReceived below).
    if (auto w13 = g.wv.As<ICoreWebView2_13>()) {
      ComPtr<ICoreWebView2Profile> p;
      if (SUCCEEDED(w13->get_Profile(p.Put())) && p)
        if (auto p4 = p.As<ICoreWebView2Profile4>())
          p4->SetPermissionState(COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS, discord::kOrigin,
                                 COREWEBVIEW2_PERMISSION_STATE_ALLOW,
                                 Callback<ICoreWebView2SetPermissionStateCompletedHandler>(
                                     [](HRESULT) -> HRESULT { return S_OK; }).Get());
    }
#ifdef FLOAT_SELFTEST
    AddRequestFilter((std::wstring(discord::kTestPage) + L"*").c_str());  // its tests, on Discord's origin
#endif
  } else {
    // The player page is served from the exe; nothing for its path goes out.
    // Blocked ad / tracking requests (BlockAds) are answered here too.
    AddRequestFilter((std::wstring(kPlayerPrefix) + L"*").c_str());
    if (g.cfg.youtubeHome) AddRequestFilter((std::wstring(kLightPrefix) + L"*").c_str());
    if (g.cfg.blockAds)
      for (const wchar_t* p : kBlocked) AddRequestFilter(p);
  }
  g.wv->add_WebResourceRequested(
      Callback<ICoreWebView2WebResourceRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
            ComPtr<ICoreWebView2WebResourceRequest> req;
            CoStr uri;
            if (FAILED(a->get_Request(req.Put())) || !req || FAILED(req->get_Uri(uri.Put()))) return S_OK;
            bool page = IsPlayerUrl(uri.Get()) || IsLightUrl(uri.Get());
#ifdef FLOAT_SELFTEST
            page = page || (g.discord && IsLocalPage(uri.Get(), discord::kTestPage, L""));
#endif
            auto resp = page ? PageResponse(uri.Get()) : EmptyResponse();
            if (resp) a->put_Response(resp.Get());
            return S_OK;
          }).Get(), &t);

  g.wv->add_NavigationStarting(
      Callback<ICoreWebView2NavigationStartingEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
            if (w != g.wv.Get()) return S_OK;
            CoStr uri;
            if (FAILED(a->get_Uri(uri.Put()))) return S_OK;
            std::wstring u = uri.Get();
            if (g.discord) {  // the Discord window stays on Discord: other pages open in the main window
              if (IsWebUrl(u) && !discord::IsDiscordPage(u)) {
                a->put_Cancel(TRUE);
                HandOff(u);
              }
              return S_OK;
            }
            lightHomeNavigation = 0;
            if (g.cfg.youtubeHome && IsLocalPage(u, kLightPrefix, L"home"))
              a->get_NavigationId(&lightHomeNavigation);
            if (!lightHomeNavigation || u != lightHomeRetryUrl) lightHomeRetryUrl.clear();
            if (IsPlayerUrl(u)) watchPageVideo.clear();
            if (auto a3 = ComPtr<ICoreWebView2NavigationStartingEventArgs>::Ref(a)
                              .As<ICoreWebView2NavigationStartingEventArgs3>()) {
              COREWEBVIEW2_NAVIGATION_KIND kind;
              if (SUCCEEDED(a3->get_NavigationKind(&kind)) &&
                  kind == COREWEBVIEW2_NAVIGATION_KIND_BACK_OR_FORWARD) return S_OK;
            }
            // YouTube's home and search: Float's light page instead.
            std::wstring light = g.cfg.youtubeHome ? LightUrl(u) : L"";
            if (!light.empty()) {
              a->put_Cancel(TRUE);
              QueueNavigation(light);
              return S_OK;
            }
            YouTubeRef ref;
            if (!WantsPlayer(u, &ref)) return S_OK;
            a->put_Cancel(TRUE);
            QueueNavigation(PlayerUrl(ref));
            return S_OK;
          }).Get(), &t);
  g.wv->add_WebMessageReceived(
      Callback<ICoreWebView2WebMessageReceivedEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
            if (w != g.wv.Get() || !g.hwnd) return S_OK;
            CoStr source, current, message;
            if (SUCCEEDED(a->get_Source(source.Put())) && SUCCEEDED(w->get_Source(current.Put())) &&
                wcscmp(source.Get(), current.Get()) == 0 &&
                SUCCEEDED(a->TryGetWebMessageAsString(message.Put()))) OnWebMessage(message.Get());
            return S_OK;
          }).Get(), &t);

  // Popups: user clicks open in this window, everything else is dropped.
  g.wv->add_NewWindowRequested(
      Callback<ICoreWebView2NewWindowRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
            BOOL user = FALSE;
            a->get_IsUserInitiated(&user);
            a->put_Handled(TRUE);
            CoStr uri;
            if (g.discord) {  // a link in a message (after Discord's "leaving Discord?"): the main window
              if (user && SUCCEEDED(a->get_Uri(uri.Put())) && IsWebUrl(uri.Get())) {
                if (discord::IsDiscordPage(uri.Get())) g.wv->Navigate(uri.Get());
                else HandOff(uri.Get());
              }
              return S_OK;
            }
            if (user && SUCCEEDED(a->get_Uri(uri.Put())) && IsWebUrl(uri.Get())) {
              // The player's title or logo: "watch on YouTube" for that video.
              YouTubeRef ref;
              if (IsPlayerUrl(g.url) && ParseYouTube(uri.Get(), &ref))
                watchPageVideo = ref.id.empty() ? ref.list : ref.id;
              g.wv->Navigate(uri.Get());
            }
            return S_OK;
          }).Get(), &t);

  g.wv->add_DocumentTitleChanged(
      Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
          [](ICoreWebView2* w, IUnknown*) -> HRESULT {
            CoStr title;
            w->get_DocumentTitle(title.Put());
            UpdateTitle(title.Get());
            return S_OK;
          }).Get(), &t);

  g.wv->add_SourceChanged(
      Callback<ICoreWebView2SourceChangedEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2SourceChangedEventArgs* a) -> HRESULT {
            CoStr src;
            w->get_Source(src.Put());
            g.url = src.Get();
            if (IsWebUrl(g.url)) g.cfg.lastUrl = g.url;
            // YouTube opens videos without loading a new document: replace
            // that history entry with the player page.
            BOOL newDocument = TRUE;
            YouTubeRef ref;
            if (w == g.wv.Get() && SUCCEEDED(a->get_IsNewDocument(&newDocument)) && !newDocument)
              ScheduleSettledTrim();  // YouTube changed page without loading a document
            if (w == g.wv.Get() && !newDocument && WantsPlayer(g.url, &ref)) {
              std::wstring js = L"location.replace('" + PlayerUrl(ref) + L"')";
              RunScript(js.c_str());
            }
            return S_OK;
          }).Get(), &t);

  // A download or an empty response can leave the current document in place.
  // Retire its fit request only when WebView2 starts loading a replacement.
  g.wv->add_ContentLoading(
      Callback<ICoreWebView2ContentLoadingEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2ContentLoadingEventArgs* a) -> HRESULT {
            if (w != g.wv.Get()) return S_OK;
            committedNavigation = 0;
            BOOL errorPage = FALSE;
            if (SUCCEEDED(a->get_IsErrorPage(&errorPage)) && !errorPage)
              a->get_NavigationId(&committedNavigation);
            activeFitRequest = 0;
            if (g.fitShown) OnFitShown(false);  // a new page loads at full speed
            return S_OK;
          }).Get(), &t);

  if (auto w2 = g.wv.As<ICoreWebView2_2>()) {
    w2->add_DOMContentLoaded(
        Callback<ICoreWebView2DOMContentLoadedEventHandler>(
            [](ICoreWebView2* w, ICoreWebView2DOMContentLoadedEventArgs* a) -> HRESULT {
              if (w != g.wv.Get()) return S_OK;
              UINT64 navigation = 0;
              if (g.fit && !activeFitRequest && committedNavigation &&
                  SUCCEEDED(a->get_NavigationId(&navigation)) && navigation == committedNavigation)
                RequestFit();
              return S_OK;
            }).Get(), &t);
  }

  g.wv->add_NavigationCompleted(
      Callback<ICoreWebView2NavigationCompletedEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
            if (w != g.wv.Get()) return S_OK;
            UINT64 navigation = 0;
            if (FAILED(a->get_NavigationId(&navigation)) || !navigation) return S_OK;
            if (RecoverLightHome(w, a, navigation) || navigation != committedNavigation) return S_OK;
            BOOL ok = FALSE;
            if (g.fit && !activeFitRequest && SUCCEEDED(a->get_IsSuccess(&ok)) && ok) RequestFit();
            ScheduleSettledTrim();
#ifdef FLOAT_SELFTEST
            SelfTestOnNavigation();
#endif
            return S_OK;
          }).Get(), &t);

  g.wv->add_ContainsFullScreenElementChanged(
      Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
          [](ICoreWebView2* w, IUnknown*) -> HRESULT {
            // Default: the page's fullscreen fills this (small) window.
            BOOL fs = FALSE;
            w->get_ContainsFullScreenElement(&fs);
            if (fs && g.cfg.fullscreenToMonitor && !g.fullscreen) ToggleFullscreen(true);
            else if (!fs && g.fullscreen && g.fullscreenByPage) ToggleFullscreen(false);
            return S_OK;
          }).Get(), &t);

  // A player never needs camera, mic, location, notifications...
  // The Discord window: notifications from Discord's own pages (D-2), nothing else.
  g.wv->add_PermissionRequested(
      Callback<ICoreWebView2PermissionRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) -> HRESULT {
            COREWEBVIEW2_PERMISSION_KIND k = COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION;
            a->get_PermissionKind(&k);
            CoStr asker;
            if (k == COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY)
              a->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);
            else if (g.discord && k == COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS &&
                     SUCCEEDED(a->get_Uri(asker.Put())) && discord::IsDiscordPage(asker.Get()))
              a->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);
            else if (k != COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION)
              a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
#ifdef FLOAT_SELFTEST
            COREWEBVIEW2_PERMISSION_STATE st = COREWEBVIEW2_PERMISSION_STATE_DEFAULT;
            a->get_State(&st);
            ++SelfTestSecurity().asked;
            if (st == COREWEBVIEW2_PERMISSION_STATE_ALLOW && k != COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY)
              SelfTestSecurity().allowed += std::to_wstring((int)k) + L",";
#endif
            return S_OK;
          }).Get(), &t);

  // D-2: the Discord page's notifications. In VR: under the eyes there (VrNotify),
  // not on the desktop; otherwise Windows shows them as usual.
  if (auto w24 = g.discord ? g.wv.As<ICoreWebView2_24>() : ComPtr<ICoreWebView2_24>())
    w24->add_NotificationReceived(
        Callback<ICoreWebView2NotificationReceivedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NotificationReceivedEventArgs* a) -> HRESULT {
              ComPtr<ICoreWebView2Notification> n;
              if (FAILED(a->get_Notification(n.Put())) || !n) return S_OK;
              CoStr title, body;
              n->get_Title(title.Put());
              n->get_Body(body.Put());
#ifdef FLOAT_SELFTEST
              SelfTestOnMessage(std::wstring(L"notify:") + title.Get() + L"|" + body.Get());
#endif
              if (VrNotify(n.Get(), title.Get(), body.Get())) a->put_Handled(TRUE);
              return S_OK;
            }).Get(), &t);

  g.wv->add_ProcessFailed(
      Callback<ICoreWebView2ProcessFailedEventHandler>(
          [](ICoreWebView2* w, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
            COREWEBVIEW2_PROCESS_FAILED_KIND k;
            if (FAILED(a->get_ProcessFailedKind(&k))) return S_OK;
            if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
              PostMessageW(g.hwnd, WM_APP_REINIT, 0, 0);
            else if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)
              w->Reload();
            return S_OK;
          }).Get(), &t);

  // Playback only: no downloads.
  if (auto w4 = g.wv.As<ICoreWebView2_4>()) {
    w4->add_DownloadStarting(
        Callback<ICoreWebView2DownloadStartingEventHandler>(
            [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) -> HRESULT {
              a->put_Cancel(TRUE);
              a->put_Handled(TRUE);
#ifdef FLOAT_SELFTEST
              ++SelfTestSecurity().downloads;
              CoStr path;
              if (SUCCEEDED(a->get_ResultFilePath(path.Put()))) SelfTestSecurity().downloadPath = path.Get();
#endif
              return S_OK;
            }).Get(), &t);
  }

  // Replace the browser context menu with Float's (keep it for text fields
  // and selections so copy / paste still work).
  if (auto w11 = g.wv.As<ICoreWebView2_11>()) {
    w11->add_ContextMenuRequested(
        Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) -> HRESULT {
              if (VrRightClicked()) {  // #8: not on the PC's screen, which VR does not show: Float's in VR (#9)
                a->put_Handled(TRUE);
                VrShowMenu();
                return S_OK;
              }
              ComPtr<ICoreWebView2ContextMenuTarget> target;
              a->get_ContextMenuTarget(target.Put());
              BOOL editable = FALSE, selection = FALSE;
              if (target) {
                target->get_IsEditable(&editable);
                target->get_HasSelection(&selection);
              }
              if (editable || selection) return S_OK;
              a->put_Handled(TRUE);
              PostMessageW(g.hwnd, WM_APP_MENU, 0, 0);
              return S_OK;
            }).Get(), &t);
  }

  g.ctrl->add_AcceleratorKeyPressed(
      Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
          [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
            COREWEBVIEW2_KEY_EVENT_KIND kind;
            a->get_KeyEventKind(&kind);
            if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
                kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)
              return S_OK;
            UINT vk = 0;
            a->get_VirtualKey(&vk);
            COREWEBVIEW2_PHYSICAL_KEY_STATUS st{};
            a->get_PhysicalKeyStatus(&st);
            if (UINT cmd = KeyToCommand(vk, st.WasKeyDown != 0)) {
              a->put_Handled(TRUE);
              PostMessageW(g.hwnd, WM_APP_CMD, cmd, 0);
            }
            return S_OK;
          }).Get(), &t);

  Layout();
  UpdatePageVisible();
  if (GetForegroundWindow() == g.hwnd && !g.urlBar)
    g.ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  InitialNavigation();
}

}  // namespace

void ClearYouTubeWorker(void (*then)()) {
  HRESULT hr = E_FAIL;
  if (g.wv)
    hr = g.wv->CallDevToolsProtocolMethod(
        L"Storage.clearDataForOrigin",
        L"{\"origin\":\"https://www.youtube.com\",\"storageTypes\":\"service_workers,cache_storage\"}",
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([then](HRESULT, LPCWSTR) -> HRESULT {
          if (then) then();
          return S_OK;
        }).Get());
  if (FAILED(hr) && then) then();
}

void BlockYouTubeWorker(bool on) {
  if (!g.wv) return;
  if (!on) {
    if (!noServiceWorkerScript.empty()) g.wv->RemoveScriptToExecuteOnDocumentCreated(noServiceWorkerScript.c_str());
    noServiceWorkerScript.clear();
    return;
  }
  if (!noServiceWorkerScript.empty()) return;
  g.wv->AddScriptToExecuteOnDocumentCreated(
      kNoServiceWorker,
      Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([](HRESULT hr, LPCWSTR id) -> HRESULT {
        if (SUCCEEDED(hr) && id) noServiceWorkerScript = id;
        return S_OK;
      }).Get());
}

#ifdef FLOAT_SELFTEST
int SelfTestLightHomeReloads() { return lightHomeReloads; }
SelfTestSecurityLog& SelfTestSecurity() {
  static SelfTestSecurityLog log;
  return log;
}
#endif


void BrowserInit() {
  // Black instead of a white flash while the first page loads.
  SetEnvironmentVariableW(L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", L"FF000000");
  auto opts = ComPtr<ICoreWebView2EnvironmentOptions>::Adopt(new EnvOptions(BrowserArguments()));

  HRESULT hr = CreateEnvironment(
      g.dataDir.c_str(), opts.Get(),
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (!g.hwnd) return S_OK;
            if (FAILED(hr) || !env) {
              PostMessageW(g.hwnd, WM_APP_INITFAIL, (WPARAM)(FAILED(hr) ? hr : E_FAIL), 0);
              return S_OK;
            }
            g.env = ComPtr<ICoreWebView2Environment>::Ref(env);
            auto done = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                  if (FAILED(hr) || !c) {
                    if (g.hwnd) PostMessageW(g.hwnd, WM_APP_INITFAIL, (WPARAM)(FAILED(hr) ? hr : E_FAIL), 0);
                    return S_OK;
                  }
                  OnControllerCreated(c);
                  return S_OK;
                });
            // The Discord window: a profile of its own (its login and storage, its
            // tracking prevention), in the same browser process as the main window.
            ComPtr<ICoreWebView2ControllerOptions> options;
            auto env10 = g.env.As<ICoreWebView2Environment10>();
            HRESULT h2 = E_NOINTERFACE;
            if (g.discord && env10 && SUCCEEDED(env10->CreateCoreWebView2ControllerOptions(options.Put())) &&
                options && SUCCEEDED(options->put_ProfileName(L"Discord")))
              h2 = env10->CreateCoreWebView2ControllerWithOptions(g.hwnd, options.Get(), done.Get());
            else
              h2 = env->CreateCoreWebView2Controller(g.hwnd, done.Get());
            if (FAILED(h2)) PostMessageW(g.hwnd, WM_APP_INITFAIL, (WPARAM)h2, 0);
            return S_OK;
          }).Get());
  if (FAILED(hr)) PostMessageW(g.hwnd, WM_APP_INITFAIL, (WPARAM)hr, 0);
}

// MediaBufferMB: how much a page's MSE buffers may hold. Chromium keeps
// played video until a buffer holds 150 MB (audio 12 MB) unless the player
// removes it, which many do not: memory grows for the first several minutes
// of every video. With a lower limit Chromium drops played data first.
std::wstring MediaBufferArgs() {
  int mb = g.cfg.mediaBufferMb;
  if (mb <= 0) return L"";
  return L"--mse-video-buffer-size-limit-mb=" + std::to_wstring(mb) +
         L" --mse-audio-buffer-size-limit-mb=" + std::to_wstring(mb >= 16 ? mb / 8 : 2);
}

std::wstring BrowserArguments() {
  return MergeBrowserArgs({kBaseArgs, g.cfg.memorySaver ? kSaverArgs : L"", kVrArgs, kVrEditionArgs,
                           MediaBufferArgs(), g.cfg.browserArgs});
}

void BrowserShutdown() {
  activeFitRequest = 0;
  committedNavigation = 0;
  lightHomeNavigation = 0;
  lightHomeRetryUrl.clear();
  g.fitShown = g.trimNow = g.memLow = false;
  if (g.hwnd) RemovePropW(g.hwnd, kMemoryLowProp);
  if (g.ctrl) g.ctrl->Close();
  g.wv.Reset();
  g.ctrl.Reset();
  g.env.Reset();
}

void Navigate(const std::wstring& input) {
  if (!g.wv) return;
  std::wstring u = NormalizeInput(input, g.cfg.searchUrl);
  if (u.empty()) return;
  if (FAILED(g.wv->Navigate(u.c_str()))) {
    // Not a valid URL after all: search for it instead.
    g.wv->Navigate(MakeSearchUrl(Trim(input), g.cfg.searchUrl).c_str());
  }
}

void NavigatePending() {
  if (!g.wv || pendingNavigation.empty()) return;
  g.wv->Navigate(pendingNavigation.c_str());
  pendingNavigation.clear();
}

void SwitchYouTubePage() {
  YouTubeRef ref;
  if (!g.wv || !ParseYouTube(g.url, &ref)) return;
  if (IsPlayerUrl(g.url)) {
    watchPageVideo = ref.id.empty() ? ref.list : ref.id;
    g.wv->Navigate(WatchUrl(ref).c_str());
  } else {
    watchPageVideo.clear();
    g.wv->Navigate(PlayerUrl(ref).c_str());
  }
}

void NavigateHome() {
  if (!g.wv) return;
  SetFit(false);  // the start page has no video
  if (g.discord) {
    g.wv->Navigate(discord::kHome);
    return;
  }
  if (!g.cfg.homeUrl.empty()) Navigate(g.cfg.homeUrl);
  else if (g.cfg.youtubeHome && !g.cfg.homeSites) g.wv->Navigate((std::wstring(kLightPrefix) + L"home").c_str());
  else g.wv->NavigateToString(HomeHtml().c_str());  // StartPage=sites, or YouTubeHome=0
}

void GoBack() { if (g.wv) g.wv->GoBack(); }
void GoForward() { if (g.wv) g.wv->GoForward(); }
void Reload() { if (g.wv) g.wv->Reload(); }

void SetFit(bool on) {
  g.fit = on;
  if (on) RequestFit();
  else {
    activeFitRequest = 0;
    OnFitShown(false);
    RunScript(L"window.__float&&__float.fit(false)");
  }
}

// While a video is fitted, everything else on the page is hidden and idle.
// After a few seconds Float asks WebView2 for its LOW memory target, which
// releases what the page is not using (its scripts, images and caches for
// the hidden parts); the video pipeline keeps running. Back to NORMAL as soon
// as the page is shown again or another page loads.
void OnFitShown(bool shown) {
  g.fitShown = shown;
  g.trimNow = false;
  if (g.hwnd) {
    KillTimer(g.hwnd, kTrimTimer);
    if (shown && g.cfg.trimInFit) SetTimer(g.hwnd, kTrimTimer, 5000, nullptr);
  }
  UpdateMemoryTarget();
}

namespace {

uint64_t FileTime64(const FILETIME& f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }

uint64_t BornAt(HANDLE h) {
  FILETIME c{}, e, k, u;
  return GetProcessTimes(h, &c, &e, &k, &u) ? FileTime64(c) : 0;
}

std::wstring ImagePath(HANDLE h) {
  wchar_t b[MAX_PATH * 2];
  DWORD n = ARRAYSIZE(b);
  return QueryFullProcessImageNameW(h, 0, b, &n) ? std::wstring(b, n) : L"";
}

bool IsWebView2Image(const std::wstring& path) {
  size_t slash = path.find_last_of(L"\\/");
  return _wcsicmp(path.c_str() + (slash == std::wstring::npos ? 0 : slash + 1), L"msedgewebview2.exe") == 0;
}

// PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 2004+), spelled out for older SDKs.
struct PmcEx2 {
  DWORD cb;
  DWORD PageFaultCount;
  SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
      QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage,
      PrivateUsage, PrivateWorkingSetSize;
  ULONG64 SharedCommitUsage;
};

void ReadCounters(HANDLE h, vrbench::Proc* p) {
  PmcEx2 m{};
  m.cb = sizeof(m);
  bool ok = GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m));
  if (ok) {
    p->privateWs = m.PrivateWorkingSetSize;
  } else {
    m.cb = sizeof(PROCESS_MEMORY_COUNTERS_EX);
    ok = GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), m.cb);
  }
  FILETIME c, e, k, u;
  if (!ok || !GetProcessTimes(h, &c, &e, &k, &u)) return;
  p->ws = m.WorkingSetSize;
  p->commit = m.PrivateUsage;
  p->faults = m.PageFaultCount;
  p->cpu = FileTime64(k) + FileTime64(u);
  p->read = true;
}

int KindOf(COREWEBVIEW2_PROCESS_KIND k) {
  switch (k) {
    case COREWEBVIEW2_PROCESS_KIND_BROWSER: return vrbench::kBrowser;
    case COREWEBVIEW2_PROCESS_KIND_RENDERER: return vrbench::kRenderer;
    case COREWEBVIEW2_PROCESS_KIND_GPU: return vrbench::kGpuProcess;
    case COREWEBVIEW2_PROCESS_KIND_UTILITY: return vrbench::kUtility;
    default: return vrbench::kOther;
  }
}

}  // namespace

// #13 P0: all of Float's processes, both windows' (they share one WebView2
// browser): this window's host, the other window's host (the same exe: the
// same WebView2 data), the browser's processes (GetProcessInfos), and the
// WebView2 processes any of them started (the crash handler is in no list).
// Each once, by PID and creation time. With `counters`, each one's memory
// and CPU; one Windows does not let Float read stays in the set, unread.
std::vector<vrbench::Proc> FloatProcessSet(bool counters) {
  std::vector<vrbench::Proc> set;
  DWORD self = GetCurrentProcessId();
  std::wstring exe = ImagePath(GetCurrentProcess());
  // A process as `kind`. notBefore: its creation time is not before it (a
  // child is younger than its parent: else the PID was reused). image: the
  // exe it must run (empty: msedgewebview2.exe).
  auto look = [&](DWORD pid, int kind, uint64_t notBefore, const std::wstring& image) {
    vrbench::Proc p;
    p.pid = pid;
    p.kind = kind;
    HANDLE h = pid == self ? GetCurrentProcess() : OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
      // Listed by WebView2 but not open to Float (another session's sandbox?): counted, unread.
      if (kind != vrbench::kOther && image.empty()) vrbench::AddProc(&set, p);
      return;
    }
    p.born = BornAt(h);
    std::wstring path = pid == self ? exe : ImagePath(h);
    bool ours = p.born >= notBefore &&
                (image.empty() ? IsWebView2Image(path) : _wcsicmp(path.c_str(), image.c_str()) == 0);
    if (ours && counters) ReadCounters(h, &p);
    if (pid != self) CloseHandle(h);
    if (ours) vrbench::AddProc(&set, p);
  };
  look(self, g.discord ? vrbench::kHostDiscord : vrbench::kHostMain, 0, exe);
  DWORD other = 0;
  if (HWND w = FindWindowW(g.discord ? kMainClass : kDiscordClass, nullptr)) GetWindowThreadProcessId(w, &other);
  if (other && other != self && !exe.empty())
    look(other, g.discord ? vrbench::kHostMain : vrbench::kHostDiscord, 0, exe);
  ComPtr<ICoreWebView2ProcessInfoCollection> list;
  auto env8 = g.env.As<ICoreWebView2Environment8>();
  UINT n = 0;
  if (env8 && SUCCEEDED(env8->GetProcessInfos(list.Put())) && list && SUCCEEDED(list->get_Count(&n))) {
    for (UINT i = 0; i < n; ++i) {
      ComPtr<ICoreWebView2ProcessInfo> info;
      COREWEBVIEW2_PROCESS_KIND kind = COREWEBVIEW2_PROCESS_KIND_BROWSER;
      INT32 pid = 0;
      if (SUCCEEDED(list->GetValueAtIndex(i, info.Put())) && info && SUCCEEDED(info->get_ProcessId(&pid)) &&
          pid > 0 && SUCCEEDED(info->get_Kind(&kind)))
        look((DWORD)pid, KindOf(kind), 0, L"");
    }
  }
  // The WebView2 processes started by those (the tree, as Windows has it now).
  struct Entry { DWORD pid, parent; };
  std::vector<Entry> all;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
      if (_wcsicmp(pe.szExeFile, L"msedgewebview2.exe") == 0) all.push_back({pe.th32ProcessID, pe.th32ParentProcessID});
    CloseHandle(snap);
  }
  for (size_t i = 0; i < set.size(); ++i) {
    if (!set[i].born) continue;  // unread: its children cannot be told from a reused PID's
    for (const Entry& e : all) {
      if (e.parent != set[i].pid) continue;
      bool known = false;
      for (const vrbench::Proc& o : set) known = known || o.pid == e.pid;
      if (!known) look(e.pid, vrbench::kOther, set[i].born, L"");
    }
  }
  return set;
}

const wchar_t kMemoryLowProp[] = L"FloatMemoryLow";

// LOW makes WebView2 trim the page's renderer. The other processes are
// trimmed here: Float itself, and the WebView2 processes of its browser (the
// browser, the GPU process, utilities, renderers where Windows lets Float open
// them). Their pages go to the standby list; what playback keeps using is
// faulted straight back, the rest stays out until it is needed.
// #13 P1: the browser is shared with the other Float window (the Discord
// window, or the video one). While that one is in use (its memory target not
// LOW: no kMemoryLowProp), only Float itself: the shared processes, its host
// and its renderer are working for it. The last of the two to go LOW trims them.
int TrimProcessTree() {
  int n = SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1) ? 1 : 0;
  DWORD self = GetCurrentProcessId();
  HWND other = FindWindowW(g.discord ? kMainClass : kDiscordClass, nullptr);
  DWORD otherPid = 0;
  if (other && !GetPropW(other, kMemoryLowProp)) GetWindowThreadProcessId(other, &otherPid);
  if (otherPid && otherPid != self) {  // in use, if it is this same Float (another copy has a browser of its own)
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, otherPid);
    bool same = h && _wcsicmp(ImagePath(h).c_str(), ImagePath(GetCurrentProcess()).c_str()) == 0;
    if (h) CloseHandle(h);
    if (same) return n;
  }
  for (const vrbench::Proc& p : FloatProcessSet(false)) {
    if (p.pid == self || !p.born) continue;  // unread: maybe not ours any more
    HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
    if (!h) continue;
    if (BornAt(h) == p.born && SetProcessWorkingSetSize(h, (SIZE_T)-1, (SIZE_T)-1)) ++n;  // the same process
    CloseHandle(h);
  }
  return n;
}

// Float and the WebView2 processes of its browser (shared with the other Float
// window): renderers, the GPU process, utilities.
std::vector<DWORD> FloatProcesses() {
  std::vector<DWORD> pids;
  for (const vrbench::Proc& p : FloatProcessSet(false)) pids.push_back(p.pid);
  return pids;
}

DWORD BrowserGpuProcess() {
  ComPtr<ICoreWebView2ProcessInfoCollection> list;
  auto env8 = g.env.As<ICoreWebView2Environment8>();
  UINT n = 0;
  if (!env8 || FAILED(env8->GetProcessInfos(list.Put())) || !list || FAILED(list->get_Count(&n))) return 0;
  for (UINT i = 0; i < n; ++i) {
    ComPtr<ICoreWebView2ProcessInfo> p;
    COREWEBVIEW2_PROCESS_KIND kind = COREWEBVIEW2_PROCESS_KIND_BROWSER;
    INT32 pid = 0;
    if (SUCCEEDED(list->GetValueAtIndex(i, p.Put())) && p && SUCCEEDED(p->get_Kind(&kind)) &&
        kind == COREWEBVIEW2_PROCESS_KIND_GPU && SUCCEEDED(p->get_ProcessId(&pid)) && pid > 0)
      return (DWORD)pid;
  }
  return 0;
}

void UpdateMemoryTarget() {
  auto w19 = g.wv.As<ICoreWebView2_19>();
  if (!w19 || !g.hwnd) return;
  bool low = IsIconic(g.hwnd) || (g.fitShown && g.trimNow) || g.background;
  if (FAILED(w19->put_MemoryUsageTargetLevel(low ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW
                                               : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL))) return;
  // Marked first: the other window, trimming, sees this one LOW too.
  if (low) SetPropW(g.hwnd, kMemoryLowProp, reinterpret_cast<HANDLE>(1));
  else RemovePropW(g.hwnd, kMemoryLowProp);
  if (low && !g.memLow && (g.cfg.trimInFit || g.background)) TrimProcessTree();
  g.memLow = low;
}

// The page drawn (WebView2 visible), or not: minimized, or (#13 P1) resting in
// VR (out of sight and not in use) or hidden for the measurement. Not drawn, it
// gives the capture no frames and the GPU no work; its video and sound go on.
void UpdatePageVisible() {
  if (g.ctrl && g.hwnd) g.ctrl->put_IsVisible(!IsIconic(g.hwnd) && !VrPageResting());
}

void SetMuted(bool on) {
  g.muted = on;
  if (auto w8 = g.wv.As<ICoreWebView2_8>()) w8->put_IsMuted(on);
}

void RunScript(const wchar_t* js) {
  if (!g.wv) return;
  static ComPtr<ICoreWebView2ExecuteScriptCompletedHandler> ignore =
      Callback<ICoreWebView2ExecuteScriptCompletedHandler>([](HRESULT, LPCWSTR) { return S_OK; });
  g.wv->ExecuteScript(js, ignore.Get());
}

std::wstring HomeHtml() {
  std::wstring html = LoadTextResource(IDR_HOME_HTML);
  std::wstring sites;
  for (const auto& s : g.cfg.sites) {
    sites += L"<a href=\"" + HtmlEscape(s.second) + L"\">" + HtmlEscape(s.first) + L"</a>";
  }
  Replace(html, L"{{SITES}}", sites);
  Replace(html, L"{{SEARCH}}", JsString(g.cfg.searchUrl));
  Replace(html, L"{{VERSION}}", L"" FLOAT_VER_TEXT);
  return html;
}
