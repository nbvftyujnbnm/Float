// --selftest <dir>: drives the real window + WebView2 through the main
// features and writes selftest.json plus screenshots. Built only with
// -DFLOAT_SELFTEST=ON (CI); release builds do not contain this file.
#include "app.h"
#include "version.h"

#include <psapi.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "discord.h"
#include "resource.h"
#include "vr_bench.h"

int g_selftestExit = 1;

namespace {

const UINT kStepTimer = 42, kWatchdogTimer = 43;
int g_step = 0;
bool g_failNextLightHome = false;
bool g_lightHome404 = false;
float g_vrDpr = 1;           // the VR test page's devicePixelRatio
std::wstring g_vrKeyboard;   // what SteamVR's keyboard was asked for
std::wstring g_vrSeen, g_vrAway;  // V-4: the capture before and while out of sight
RECT g_vrOnScreen{};  // where the window was before the off-screen capture test
std::wstring g_swPage, g_swBefore, g_swCleared, g_swAfter;  // YouTube's service worker registrations
int g_swReloads = 0;         // light-page reloads after a 404, before the navigation under test
// The service worker registrations of the page's origin, into window.__swr (read in the next step).
const wchar_t kSwList[] =
    L"(()=>{window.__swr=null;if(!navigator.serviceWorker)return window.__swr=['no api'];"
    L"navigator.serviceWorker.getRegistrations().then(r=>{window.__swr=r.map(x=>x.scope)},"
    L"e=>{window.__swr=['error '+e]});return location.href})()";
const wchar_t kLightHome[] = L"https://www.youtube.com/_float/home";
const wchar_t kLightShown[] =
    L"(()=>({pass:location.pathname==='/_float/home'&&!!document.getElementById('q'),title:document.title}))()";
int g_failures = 0;
std::wstring g_results;
std::wstring g_aspectMsg;
std::wstring g_ytMsg;  // the player page asked for the watch page (code)
std::wstring g_ytBefore, g_ytPlayer, g_ytLength, g_ytWatch;  // #10: the pages around the switch
bool g_ytWatched = false;
std::wstring g_slopShake, g_slopJerk;  // #7: the page's mouse events for a shaken / a jerked laser click
std::wstring g_vrMenu, g_vrClose;  // #9: the VR menu's items, and after "close" was pressed once
bool g_vrMenuOk = false, g_vrMuted = false;
int g_vrOpacity = 100, g_vrFainter = 100;
int g_menuAsks = 0;        // #8: Float's menu asked for (WM_APP_MENU) ...
bool g_menuQuiet = false;  // ... and not shown (it would wait for a click)
std::wstring g_editMsg;  // a text field clicked (float.js: edit:1:text for one line)
std::wstring g_notifyMsg;  // the Discord page's notification (browser.cpp: notify:title|body)
std::wstring g_vstatsMsg;  // #13: the last video reading from float.js (vstats:...)
COLORREF g_px100 = 0, g_px50 = 0;
bool g_shot100 = false;

std::wstring JsonStr(const std::wstring& s) {
  std::wstring o = L"\"";
  for (wchar_t c : s) {
    if (c == L'"' || c == L'\\') { o += L'\\'; o += c; }
    else if (c < 0x20) o += L' ';
    else o += c;
  }
  return o + L"\"";
}

void Record(const wchar_t* name, bool pass, const std::wstring& detail, bool required = true) {
  if (!pass && required) ++g_failures;
  if (!g_results.empty()) g_results += L",\n";
  g_results += L"    {\"name\": " + JsonStr(name) + L", \"pass\": " + (pass ? L"true" : L"false") +
               L", \"required\": " + (required ? L"true" : L"false") + L", \"detail\": " +
               JsonStr(detail) + L"}";
}

void Next(UINT ms) {
  ++g_step;
  SetTimer(g.hwnd, kStepTimer, ms, nullptr);
}

void Eval(const wchar_t* js, std::function<void(const std::wstring&)> cb) {
  HRESULT hr = g.wv->ExecuteScript(
      js, Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
              [cb](HRESULT hr, LPCWSTR r) -> HRESULT {
                cb(SUCCEEDED(hr) && r ? std::wstring(r) : L"null");
                return S_OK;
              }).Get());
  if (FAILED(hr)) cb(L"null");
}

#ifdef FLOAT_VR
// The laser at x,y (CSS px) of the page: the overlay's mouse coordinates are
// the page's pixels with 0,0 at the bottom left.
void Laser(UINT type, float x, float y) {
  RECT c = WebViewRect();
  VrTestPointer(type, x * g_vrDpr, (float)(c.bottom - c.top) - y * g_vrDpr, 0);
}
#endif

bool Passed(const std::wstring& json) { return json.find(L"\"pass\":true") != std::wstring::npos; }

// A real click at CSS pixels: the browser's input path, so the page gets a
// trusted click with user activation, as from the mouse.
void Click(int x, int y) {
  for (const wchar_t* type : {L"mousePressed", L"mouseReleased"}) {
    wchar_t json[160];
    wsprintfW(json, L"{\"type\":\"%s\",\"x\":%d,\"y\":%d,\"button\":\"left\",\"buttons\":%d,\"clickCount\":1}",
              type, x, y, type[5] == L'P' ? 1 : 0);
    g.wv->CallDevToolsProtocolMethod(
        L"Input.dispatchMouseEvent", json,
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([](HRESULT, LPCWSTR) { return S_OK; }).Get());
  }
}

// The security tests' page (https://float.example/selftest, served by Float):
// four targets, top to bottom, each 200 x 40 CSS px from (10, y). The page's
// own script calls window.open as it loads, with no user activation: a script
// run through ExecuteScript would count as a user gesture.
const int kSecFile = 10, kSecAsk = 60, kSecDownload = 110, kSecHttps = 160;
}  // namespace

std::string SelfTestSecurityPage() {
  auto top = [](int y) { return " style=\"top:" + std::to_string(y) + "px\""; };
  return "<!doctype html><meta charset=utf-8><title>Float self-test</title>"
         "<style>body{margin:0}a,button{position:fixed;left:10px;width:200px;height:40px;display:block;margin:0}</style>"
         "<body><a id=f" + top(kSecFile) + " href=\"file:///C:/Windows/win.ini\" target=_blank>file</a>"
         "<button id=p" + top(kSecAsk) + ">ask</button>"
         "<a id=d" + top(kSecDownload) + " download=float-selftest.txt>download</a>"
         "<a id=h" + top(kSecHttps) + " href=\"https://float.example/selftest?popup=1\" target=_blank>https</a>"
         "<script>"
         "p.onclick=async()=>{const r={},no=e=>e&&e.name||String(e),md=navigator.mediaDevices;"
         "try{await md.getUserMedia({video:true});r.camera='allowed'}catch(e){r.camera=no(e)}"
         "try{await md.getUserMedia({audio:true});r.mic='allowed'}catch(e){r.mic=no(e)}"
         "try{r.notify=await Notification.requestPermission()}catch(e){r.notify=no(e)}"
         "r.geo=await new Promise(res=>{try{navigator.geolocation.getCurrentPosition(()=>res('allowed'),"
         "e=>res('error '+e.code),{timeout:4000})}catch(e){res(no(e))}});"
         "try{await navigator.clipboard.readText();r.clip='allowed'}catch(e){r.clip=no(e)}"
         "r.secure=isSecureContext;window.__s3=r};"
         "d.href=URL.createObjectURL(new Blob(['float']));"
         "if(!location.search){window.__s='first';"
         "window.__opened=String(window.open('https://float.example/selftest?script=1'))}"
         "</script>";
}

namespace {
int g_secDownloads = 0;

int Dist(COLORREF a, COLORREF b) {
  return std::abs(GetRValue(a) - GetRValue(b)) + std::abs(GetGValue(a) - GetGValue(b)) +
         std::abs(GetBValue(a) - GetBValue(b));
}

std::wstring Hex(COLORREF c) {
  wchar_t b[16];
  wsprintfW(b, L"#%02x%02x%02x", GetRValue(c), GetGValue(c), GetBValue(c));
  return b;
}

// Grabs the screen around the window (what the user actually sees,
// including layered-window blending) into <dir>\<name>.bmp.
bool ScreenShot(const wchar_t* name, COLORREF* center) {
  RECT wr;
  GetWindowRect(g.hwnd, &wr);
  RECT r = wr;
  InflateRect(&r, 24, 24);
  int w = r.right - r.left, h = r.bottom - r.top;
  HDC scr = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(scr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mem, bmp);
  BOOL ok = BitBlt(mem, 0, 0, w, h, scr, r.left, r.top, SRCCOPY | CAPTUREBLT);
  GdiFlush();
  if (ok && bits && center) {
    int cx = (wr.left + wr.right) / 2 - r.left, cy = (wr.top + wr.bottom) / 2 - r.top;
    const BYTE* p = static_cast<const BYTE*>(bits) + ((size_t)cy * w + cx) * 4;
    *center = RGB(p[2], p[1], p[0]);
  }
  if (ok && bits) {
    std::wstring path = g.selftestDir + L"\\" + name + L".bmp";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
      DWORD img = (DWORD)w * h * 4, n = 0;
      BITMAPFILEHEADER fh{};
      fh.bfType = 0x4D42;
      fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
      fh.bfSize = fh.bfOffBits + img;
      WriteFile(f, &fh, sizeof(fh), &n, nullptr);
      WriteFile(f, &bi.bmiHeader, sizeof(BITMAPINFOHEADER), &n, nullptr);
      WriteFile(f, bits, img, &n, nullptr);
      CloseHandle(f);
    }
  }
  SelectObject(mem, old);
  DeleteObject(bmp);
  DeleteDC(mem);
  ReleaseDC(nullptr, scr);
  return ok && bits;
}

// A picture made for SteamVR (RGBA) into <dir>\<name>.bmp, on grey (its clear parts seen).
bool SavePicture(const wchar_t* name, const std::vector<uint8_t>& rgba, int w, int h) {
  if (w <= 0 || h <= 0 || rgba.size() < (size_t)w * h * 4) return false;
  std::vector<uint8_t> bgra((size_t)w * h * 4);
  for (int i = 0; i < w * h; ++i) {
    bool clear = rgba[i * 4 + 3] == 0;
    bgra[i * 4 + 0] = clear ? 128 : rgba[i * 4 + 2];
    bgra[i * 4 + 1] = clear ? 128 : rgba[i * 4 + 1];
    bgra[i * 4 + 2] = clear ? 128 : rgba[i * 4 + 0];
    bgra[i * 4 + 3] = 255;
  }
  std::wstring path = g.selftestDir + L"\\" + name + L".bmp";
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  BITMAPINFOHEADER ih{};
  ih.biSize = sizeof(ih);
  ih.biWidth = w;
  ih.biHeight = -h;  // top-down
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  ih.biCompression = BI_RGB;
  BITMAPFILEHEADER fh{};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(ih);
  fh.bfSize = fh.bfOffBits + (DWORD)bgra.size();
  DWORD n = 0;
  bool ok = WriteFile(f, &fh, sizeof(fh), &n, nullptr) && WriteFile(f, &ih, sizeof(ih), &n, nullptr) &&
            WriteFile(f, bgra.data(), (DWORD)bgra.size(), &n, nullptr);
  CloseHandle(f);
  return ok;
}

// WebView2's own rendering of the page into <dir>\<name>.png.
void Preview(const wchar_t* name, std::function<void()> done = nullptr) {
  std::wstring path = g.selftestDir + L"\\" + name + L".png";
  IStream* s = nullptr;
  if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL,
                                    TRUE, nullptr, &s))) {
    if (done) done();
    return;
  }
  HRESULT hr = g.wv->CapturePreview(
      COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, s,
      Callback<ICoreWebView2CapturePreviewCompletedHandler>([s, done](HRESULT) -> HRESULT {
        s->Release();
        if (done) done();
        return S_OK;
      }).Get());
  if (FAILED(hr)) {
    s->Release();
    if (done) done();
  }
}

// ---- memory of Float and every process it started ----------------------

// PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 2004+), spelled out for older SDKs.
struct PmcEx2 {
  DWORD cb;
  DWORD PageFaultCount;
  SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
      QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage,
      PrivateUsage, PrivateWorkingSetSize;
  ULONG64 SharedCommitUsage;
};

struct Proc {
  DWORD pid = 0;
  std::wstring type;          // host, browser, renderer, gpu-process, utility:network, ...
  SIZE_T ws = 0, pws = 0, commit = 0;  // working set, private working set, private commit
  ULONGLONG cpu = 0;          // kernel + user time, 100 ns units
};

struct Snapshot {
  std::vector<Proc> procs;
  SIZE_T ws = 0, pws = 0, commit = 0;
};

// --memtest --with-discord: the Discord window's host, beside this one (#13).
// Its WebView2 processes are this window's browser's, in the tree already.
HANDLE g_snapshotPeer = nullptr;

ULONGLONG FileTime64(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

std::wstring ArgValue(const std::wstring& cmd, const wchar_t* name) {
  size_t p = cmd.find(name);
  if (p == std::wstring::npos) return L"";
  p += wcslen(name);
  size_t e = cmd.find_first_of(L" \"", p);
  return cmd.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p);
}

// "--type=utility --utility-sub-type=network.mojom.NetworkService" -> "utility:network"
std::wstring ProcessType(HANDLE h) {
  using NtQip = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
  static NtQip q = reinterpret_cast<NtQip>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
  if (!q) return L"?";
  std::vector<BYTE> buf(16384);
  ULONG len = 0;
  const ULONG kCommandLine = 60;  // ProcessCommandLineInformation
  LONG st = q(h, kCommandLine, buf.data(), (ULONG)buf.size(), &len);
  if (st < 0 && len > buf.size()) {
    buf.resize(len);
    st = q(h, kCommandLine, buf.data(), (ULONG)buf.size(), &len);
  }
  if (st < 0) return L"?";
  struct Ustr { USHORT Length, MaximumLength; PWSTR Buffer; };
  const Ustr* us = reinterpret_cast<const Ustr*>(buf.data());
  std::wstring cmd(us->Buffer, us->Length / sizeof(wchar_t));
  std::wstring type = ArgValue(cmd, L"--type=");
  if (type.empty()) return L"browser";
  if (type == L"utility") {
    std::wstring sub = ArgValue(cmd, L"--utility-sub-type=");
    size_t dot = sub.find(L'.');
    type += L":" + sub.substr(0, dot);
  }
  return type;
}

Proc ReadProc(DWORD pid, HANDLE h) {
  Proc p;
  p.pid = pid;
  PmcEx2 m{};
  m.cb = sizeof(m);
  if (GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m))) {
    p.pws = m.PrivateWorkingSetSize;
  } else {
    m.cb = sizeof(PROCESS_MEMORY_COUNTERS_EX);
    GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), m.cb);
  }
  p.ws = m.WorkingSetSize;
  p.commit = m.PrivateUsage;
  FILETIME c, e, k, u;
  if (GetProcessTimes(h, &c, &e, &k, &u)) p.cpu = FileTime64(k) + FileTime64(u);
  return p;
}

// Float plus all of its descendants (WebView2 browser, renderers, GPU,
// utilities, crash handler), found by parent PID and creation time.
Snapshot TakeSnapshot() {
  Snapshot s;
  struct Entry { DWORD pid, parent; };
  std::vector<Entry> all;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
      all.push_back({pe.th32ProcessID, pe.th32ParentProcessID});
    CloseHandle(snap);
  }
  auto created = [](HANDLE h) {
    FILETIME c{}, e, k, u;
    GetProcessTimes(h, &c, &e, &k, &u);
    return FileTime64(c);
  };
  struct Open { DWORD pid; HANDLE h; ULONGLONG born; };
  std::vector<Open> tree{{GetCurrentProcessId(), GetCurrentProcess(), created(GetCurrentProcess())}};
  for (size_t i = 0; i < tree.size(); ++i) {
    for (const auto& en : all) {
      if (en.parent != tree[i].pid || en.pid == tree[i].pid) continue;
      HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, en.pid);
      if (!h) continue;
      ULONGLONG born = created(h);
      if (born < tree[i].born) {  // PID reused by an older, unrelated process
        CloseHandle(h);
        continue;
      }
      tree.push_back({en.pid, h, born});
    }
  }
  for (size_t i = 0; i < tree.size(); ++i) {
    Proc p = ReadProc(tree[i].pid, tree[i].h);
    p.type = i == 0 ? L"host" : ProcessType(tree[i].h);
    if (i) CloseHandle(tree[i].h);
    s.ws += p.ws;
    s.pws += p.pws;
    s.commit += p.commit;
    s.procs.push_back(p);
  }
  if (g_snapshotPeer && WaitForSingleObject(g_snapshotPeer, 0) == WAIT_TIMEOUT) {
    Proc p = ReadProc(GetProcessId(g_snapshotPeer), g_snapshotPeer);
    p.type = L"host-discord";
    s.ws += p.ws;
    s.pws += p.pws;
    s.commit += p.commit;
    s.procs.push_back(p);
  }
  return s;
}

std::wstring Mb(SIZE_T b) {
  wchar_t t[32];
  swprintf(t, 32, L"%.1f", b / 1048576.0);
  return t;
}

// With `first` and the time since it: each process's CPU over that time, in
// % of one core (null for a process that started later).
std::wstring SnapshotJson(const Snapshot& s, const Snapshot* first = nullptr, ULONGLONG wallMs = 0) {
  std::wstring o = L"{\"ws_mb\": " + Mb(s.ws) + L", \"private_ws_mb\": " + Mb(s.pws) +
                   L", \"commit_mb\": " + Mb(s.commit) + L", \"processes\": [";
  for (size_t i = 0; i < s.procs.size(); ++i) {
    const Proc& p = s.procs[i];
    o += (i ? L", " : L"") + std::wstring(L"{\"type\": ") + JsonStr(p.type) + L", \"ws_mb\": " +
         Mb(p.ws) + L", \"private_ws_mb\": " + Mb(p.pws) + L", \"commit_mb\": " + Mb(p.commit);
    if (first && wallMs) {
      std::wstring cpu = L"null";
      for (const auto& a : first->procs)
        if (a.pid == p.pid && p.cpu >= a.cpu) {
          wchar_t v[32];
          swprintf(v, 32, L"%.1f", (p.cpu - a.cpu) / 10000.0 / wallMs * 100.0);
          cpu = v;
        }
      o += L", \"cpu_pct\": " + cpu;
    }
    o += L"}";
  }
  return o + L"]}";
}

// Informational line in the self-test: memory while the test video plays.
void RecordMemory() {
  Snapshot s = TakeSnapshot();
  std::wstring d = std::to_wstring(s.procs.size()) + L" processes, working set " + Mb(s.ws) +
                   L" MB, private working set " + Mb(s.pws) + L" MB, commit " + Mb(s.commit) +
                   L" MB |";
  for (const auto& p : s.procs) d += L" " + p.type + L"=" + Mb(p.ws);
  Record(L"memory_info", true, d, false);
}

POINT WindowCenter() {
  RECT r;
  GetWindowRect(g.hwnd, &r);
  return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
}

void WriteUtf8(const std::wstring& path, const std::wstring& text) {
  int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
  std::string u(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &u[0], n, nullptr, nullptr);
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f != INVALID_HANDLE_VALUE) {
    DWORD w = 0;
    WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(f);
  }
}

// A small text file written by another Float (peer.json), or "".
std::wstring ReadUtf8(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return L"";
  std::string u(64 * 1024, '\0');
  DWORD n = 0;
  if (!ReadFile(f, &u[0], (DWORD)u.size(), &n, nullptr)) n = 0;
  CloseHandle(f);
  std::wstring w(n, L'\0');
  w.resize(MultiByteToWideChar(CP_UTF8, 0, u.data(), (int)n, &w[0], (int)n));
  return w;
}

void Finish() {
  KillTimer(g.hwnd, kStepTimer);
  KillTimer(g.hwnd, kWatchdogTimer);
  CoStr ver;
  if (g.env) g.env->get_BrowserVersionString(ver.Put());
  std::wstring json = L"{\n  \"failures\": " + std::to_wstring(g_failures) +
                      L",\n  \"runtime\": " + JsonStr(ver.Get()) +
                      L",\n  \"dpi\": " + std::to_wstring(g.dpi) +
                      L",\n  \"results\": [\n" + g_results + L"\n  ]\n}\n";
  WriteUtf8(g.selftestDir + L"\\selftest.json", json);
  g_selftestExit = g_failures ? 1 : 0;
  PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
}

void Step() {
  switch (g_step) {
    case 1:  // the test page plays a 4:3 canvas stream in a small, transformed box
      ScreenShot(L"01-page", nullptr);
      Preview(L"01-page");
      Eval(L"(()=>{const v=document.querySelector('video');"
           L"return {pass:!!v&&v.readyState>=2&&!v.paused&&typeof window.__float==='object',"
           L"readyState:v&&v.readyState,paused:v&&v.paused,w:v&&v.videoWidth,h:v&&v.videoHeight,"
           L"api:typeof window.__float}})()",
           [](const std::wstring& r) {
             Record(L"page_video_playing", Passed(r), r);
             Next(100);
           });
      return;
    case 2:
      SetFit(true);
      Next(2000);
      return;
    case 3:
      Eval(L"(()=>{const v=document.querySelector('video');const r=v.getBoundingClientRect();"
           L"const hit=document.elementFromPoint(innerWidth/2,innerHeight/2);"
           L"const hv=getComputedStyle(document.querySelector('header')).visibility;"
           L"const ok=v.hasAttribute('data-float-target')&&Math.abs(r.left)<1&&Math.abs(r.top)<1"
           L"&&Math.abs(r.width-innerWidth)<1&&Math.abs(r.height-innerHeight)<1&&hit===v"
           L"&&hv==='hidden'&&v.controls===true;"
           L"return {pass:ok,rect:[r.left,r.top,r.width,r.height],viewport:[innerWidth,innerHeight],"
           L"hit:hit&&hit.tagName,header:hv,controls:v.controls}})()",
           [](const std::wstring& r) {
             Record(L"fit_layout", Passed(r), r);
             Record(L"fit_state_reported", g.fit, g.fit ? L"g.fit == true" : L"g.fit == false");
             Record(L"aspect_message", g_aspectMsg == L"aspect:960:720", g_aspectMsg);
             RECT b{};
             if (g.ctrl) g.ctrl->get_Bounds(&b);
             double ratio = (double)(b.right - b.left) / std::max<LONG>(1, b.bottom - b.top);
             wchar_t d[96];
             swprintf(d, 96, L"content %ldx%ld ratio %.3f", b.right - b.left, b.bottom - b.top, ratio);
             Record(L"window_follows_video_aspect", std::fabs(ratio - 4.0 / 3.0) < 0.03, d);
             g_shot100 = ScreenShot(L"02-fit", &g_px100);
             Preview(L"02-fit");
             RecordMemory();
             Next(200);
           });
      return;
    case 4:
      SetOpacity(50);
      Next(1500);
      return;
    case 5: {
      bool ok = ScreenShot(L"03-opacity50", &g_px50);
      std::wstring d = L"center 100%=" + Hex(g_px100) + L" 50%=" + Hex(g_px50);
      if (!g_shot100 || !ok || Dist(g_px100, 0) < 60) {
        Record(L"opacity_blends_webview", false, L"screen capture unavailable: " + d, false);
      } else {
        // Translucent but not blank: differs from opaque, still has content.
        Record(L"opacity_blends_webview", Dist(g_px100, g_px50) > 40 && Dist(g_px50, 0) > 40, d);
      }
      SetOpacity(100);
      SetClickThrough(true);
      Next(800);
      return;
    }
    case 6: {
      HWND h = WindowFromPoint(WindowCenter());
      bool through = !h || GetAncestor(h, GA_ROOT) != g.hwnd;
      wchar_t d[64];
      wsprintfW(d, L"window under cursor: %p", (void*)h);
      Record(L"clickthrough_on", through, d);
      SetClickThrough(false);
      Next(800);
      return;
    }
    case 7: {
      HWND h = WindowFromPoint(WindowCenter());
      Record(L"clickthrough_off", h && GetAncestor(h, GA_ROOT) == g.hwnd, L"");
      SetFit(false);
      Next(1000);
      return;
    }
    case 8:
      Eval(L"(()=>{const v=document.querySelector('video');"
           L"const hv=getComputedStyle(document.querySelector('header')).visibility;"
           L"const left=document.querySelectorAll('[data-float-target],[data-float-chain]').length;"
           L"const ok=!left&&!document.documentElement.hasAttribute('data-float-fit')"
           L"&&v.controls===false&&hv==='visible'&&!v.paused;"
           L"return {pass:ok,leftovers:left,controls:v.controls,header:hv,paused:v.paused}})()",
           [](const std::wstring& r) {
             Record(L"unfit_restores_page", Passed(r), r);
             ScreenShot(L"04-unfit", nullptr);
             Preview(L"04-unfit");
             Next(100);
           });
      return;
    case 9:
      SetFit(true);
      Next(6500);
      return;
    case 10:
      Record(L"initial_trim", g.fitShown && g.trimNow && g.memLow, L"");
      RunScript(L"(()=>{const old=document.querySelector('video');const v=document.createElement('video');"
                L"v.muted=true;v.srcObject=old.srcObject;old.replaceWith(v);v.play().catch(()=>{});})()");
      Next(2500);
      return;
    case 11:
      Eval(L"document.querySelector('video').hasAttribute('data-float-target')",
           [](const std::wstring& r) {
             Record(L"replacement_resets_trim", r == L"true" && g.fitShown && !g.trimNow && !g.memLow, r);
             Next(5000);
           });
      return;
    case 12:
      Record(L"replacement_trims_again", g.fitShown && g.trimNow && g.memLow, L"");
      SetFit(false);
      Next(100);
      return;
    case 13: {
      struct { const wchar_t* in; const wchar_t* out; } cases[] = {
          {L"https://www.youtube.com/watch?v=x", L"https://www.youtube.com/watch?v=x"},
          {L"  twitch.tv/foo ", L"https://twitch.tv/foo"},
          {L"C:\\Videos\\a b.mp4", L"file:///C:/Videos/a b.mp4"},
          {L"lofi hip hop", L"https://www.youtube.com/results?search_query=lofi+hip+hop"},
          {L"猫 動画", L"https://www.youtube.com/results?search_query=%E7%8C%AB+%E5%8B%95%E7%94%BB"},
      };
      bool all = true;
      std::wstring d;
      for (auto& c : cases) {
        std::wstring got = NormalizeInput(c.in, L"https://www.youtube.com/results?search_query=%s");
        if (got != c.out) {
          all = false;
          d += std::wstring(c.in) + L" -> " + got + L"; ";
        }
      }
      Record(L"normalize_input", all, d);
      {
        std::wstring m = MergeBrowserArgs(
            {L"--a --disable-features=X,Y", L"--enable-features=Z --disable-features=W",
             L"--b --enable-features=Y --a"});
        const wchar_t* want = L"--b --a --enable-features=Z,Y --disable-features=X,W";
        Record(L"merge_browser_args", m == want, m);
      }
      {
        struct { const wchar_t* in; const wchar_t* out; } yt[] = {
            {L"https://www.youtube.com/watch?v=aqz-KE-bpKQ", L"https://float.example/watch?v=aqz-KE-bpKQ"},
            {L"https://youtu.be/aqz-KE-bpKQ?t=1m30s", L"https://float.example/watch?v=aqz-KE-bpKQ&t=90"},
            {L"https://m.youtube.com/shorts/aqz-KE-bpKQ", L"https://float.example/watch?v=aqz-KE-bpKQ"},
            {L"https://www.youtube.com/live/aqz-KE-bpKQ?si=x", L"https://float.example/watch?v=aqz-KE-bpKQ"},
            {L"https://www.youtube.com/watch?v=aqz-KE-bpKQ&list=PLx0sYbCqOb8TBPRdmBHs5Iftvv9TPboYG&index=2&t=15s",
             L"https://float.example/watch?v=aqz-KE-bpKQ&list=PLx0sYbCqOb8TBPRdmBHs5Iftvv9TPboYG&t=15"},
            {L"https://www.youtube.com/watch?v=aqz-KE-bpKQ&list=RDaqz-KE-bpKQ", L"https://float.example/watch?v=aqz-KE-bpKQ"},
            {L"https://www.youtube.com/playlist?list=PLx0sYbCqOb8TBPRdmBHs5Iftvv9TPboYG",
             L"https://float.example/watch?list=PLx0sYbCqOb8TBPRdmBHs5Iftvv9TPboYG"},
            {L"https://www.youtube.com/results?search_query=a", L""},
            {L"https://www.youtube.com/watch?v=short", L""},
            {L"https://example.com/watch?v=aqz-KE-bpKQ", L""},
        };
        bool ok = true;
        std::wstring d;
        for (auto& c : yt) {
          YouTubeRef r;
          std::wstring got = ParseYouTube(c.in, &r) ? PlayerUrl(r) : L"";
          if (got != c.out) {
            ok = false;
            d += std::wstring(c.in) + L" -> " + got + L"; ";
          }
        }
        YouTubeRef back;
        if (!ParseYouTube(L"https://float.example/watch?v=aqz-KE-bpKQ&t=90", &back) ||
            WatchUrl(back) != L"https://www.youtube.com/watch?v=aqz-KE-bpKQ&t=90") {
          ok = false;
          d += L"player page -> " + WatchUrl(back);
        }
        struct { const wchar_t* in; const wchar_t* out; } light[] = {
            {L"https://www.youtube.com/", L"https://www.youtube.com/_float/home"},
            {L"https://youtube.com", L"https://www.youtube.com/_float/home"},
            {L"https://www.youtube.com/results?search_query=lofi+hip+hop&sp=x",
             L"https://www.youtube.com/_float/home?q=lofi+hip+hop"},
            {L"https://m.youtube.com/results?search_query=%E3%81%82", L"https://www.youtube.com/_float/home?q=%E3%81%82"},
            {L"https://www.youtube.com/feed/subscriptions", L"https://www.youtube.com/_float/home?tab=subs"},
            {L"https://www.youtube.com/?float=off", L""},
            {L"https://www.youtube.com/results?search_query=a&float=off", L""},
            {L"https://www.youtube.com/watch?v=aqz-KE-bpKQ", L""},
            {L"https://www.youtube.com/@channel", L"https://www.youtube.com/_float/home?ch=/@channel"},
            {L"https://www.youtube.com/@channel/streams", L"https://www.youtube.com/_float/home?ch=/@channel&tab=streams"},
            {L"https://www.youtube.com/@channel/featured", L"https://www.youtube.com/_float/home?ch=/@channel"},
            {L"https://www.youtube.com/channel/UCabcdefghijklmnopqrstuv/videos",
             L"https://www.youtube.com/_float/home?ch=/channel/UCabcdefghijklmnopqrstuv&tab=videos"},
            {L"https://www.youtube.com/c/name", L"https://www.youtube.com/_float/home?ch=/c/name"},
            {L"https://www.youtube.com/@channel/community", L""},
            {L"https://www.youtube.com/@channel/shorts", L""},
            {L"https://www.youtube.com/channel/short", L""},
            {L"https://www.youtube.com/@channel?float=off", L""},
            {L"https://www.youtube.com/_float/home", L""},
            {L"https://www.youtube.com/feed/history", L""},
            {L"https://example.com/", L""},
        };
        for (auto& c : light) {
          std::wstring got = LightUrl(c.in);
          if (got != c.out) {
            ok = false;
            d += std::wstring(L"light ") + c.in + L" -> " + got + L"; ";
          }
        }
        Record(L"youtube_urls", ok, d);
      }
      Record(L"shortcut_map", KeyToCommand(VK_F11, false) == IDM_FIT &&
                                  KeyToCommand(VK_F5, false) == IDM_RELOAD &&
                                  KeyToCommand(VK_F11, true) == IDM_NONE,
             L"");
      g.cfg.homeSites = true;  // StartPage=sites: the built-in start page; the light page is tested below
      NavigateHome();
      g.cfg.homeSites = false;
      Next(1500);
      return;
    }
    case 14:
      Eval(L"(()=>{const n=document.querySelectorAll('nav a').length;"
           L"return {pass:n>=3&&!!document.getElementById('q'),links:n}})()",
           [](const std::wstring& r) {
             Record(L"home_page", Passed(r), r);
             ScreenShot(L"05-home", nullptr);
             Preview(L"05-home");
             Next(500);
           });
      return;
    case 15:  // a YouTube video URL opens Float's player page
      Navigate(L"https://youtu.be/aqz-KE-bpKQ?t=90");
      Next(4000);
      return;
    case 16:
      Eval(L"(()=>{const f=document.querySelector('iframe');"
           L"return {pass:location.href==='https://float.example/watch?v=aqz-KE-bpKQ&t=90'&&!!f&&"
           L"f.src.startsWith('https://www.youtube.com/embed/aqz-KE-bpKQ?')&&f.src.includes('start=90'),"
           L"href:location.href,src:f&&f.src,title:document.title}})()",
           [](const std::wstring& r) {
             Record(L"youtube_player_page", Passed(r), r + L" fallback=" + g_ytMsg);
             ScreenShot(L"06-youtube-player", nullptr);
             Preview(L"06-youtube-player");
             Next(500);
           });
      return;
    case 17:  // YouTube's search opens Float's light page, which lists results from YouTube's API
      g_failNextLightHome = true;
      Navigate(L"https://www.youtube.com/results?search_query=lofi+hip+hop");
      Next(8000);
      return;
    case 18:
      Eval(L"(()=>{const n=document.querySelectorAll('[data-float-item]').length;"
           L"return {pass:location.href==='https://www.youtube.com/_float/home?q=lofi+hip+hop'&&"
           L"!!document.getElementById('list'),items:n,href:location.href,title:document.title,"
           L"note:(document.querySelector('.note')||{}).textContent||''}})()",
           [](const std::wstring& r) {
             Record(L"youtube_light_page", g_lightHome404 && Passed(r), r + (g_lightHome404 ? L" initial HTTP 404" : L""));
             // Needs YouTube's API to answer this machine: not a build failure if it does not.
             Record(L"youtube_light_results", r.find(L"\"items\":0") == std::wstring::npos &&
                                                 r.find(L"\"items\":") != std::wstring::npos, r, false);
             ScreenShot(L"07-youtube-light", nullptr);
             Preview(L"07-youtube-light");
             Next(500);
           });
      return;
    case 19:  // a channel in the light page, then its next page ("more")
      Navigate(L"https://www.youtube.com/@LofiGirl/videos");
      Next(8000);
      return;
    case 20:
      Eval(L"(()=>{const n=document.querySelectorAll('[data-float-item]').length;"
           L"const b=document.querySelector('#more button');if(b)b.click();window.__n0=n;return n})()",
           [](const std::wstring&) { Next(6000); });
      return;
    case 21:
      Eval(L"(()=>{const n=document.querySelectorAll('[data-float-item]').length;"
           L"return {pass:window.__n0>0&&n>window.__n0,first:window.__n0,after:n,href:location.href,"
           L"name:(document.querySelector('h2.ch')||{}).textContent||''}})()",
           [](const std::wstring& r) {
             // YouTube's API from this machine: recorded, not a build failure.
             Record(L"youtube_light_channel_more", Passed(r), r, false);
             Next(500);
           });
      return;
    case 22: {  // VR: the window capture that feeds the SteamVR overlay (CI has no SteamVR)
      std::wstring err;
      if (!VrCaptureTestStart(&err)) {
        Record(L"vr_capture", false, err.empty() ? L"not built with FLOAT_VR" : err, false);
        g_step = 23;
        Next(100);
        return;
      }
      // The capture sends a first frame at once, then one per change: scroll the page for more.
      Eval(L"(()=>{let n=0;const t=setInterval(()=>{scrollBy(0,n++%2?-40:40);if(n>8)clearInterval(t)},150)})()",
           [](const std::wstring&) {});
      Next(2500);
      return;
    }
    case 23: {
      std::wstring r = VrCaptureTestResult();
      VrStop();
      Record(L"vr_capture", r.find(L"\"frames\":0,") == std::wstring::npos, r, false);
      // SteamVR blends the overlay by the texture's alpha: the page must come out opaque.
      Record(L"vr_capture_opaque", r.find(L"\"center\":\"ff") != std::wstring::npos, r, false);
      // Frames by FrameArrived (the timer slow), not by polling.
      Record(L"vr_capture_events", r.find(L"\"signals\":0,") == std::wstring::npos, r, false);
      // VrOverlay=1 at start: VR on without starting SteamVR (CI has none: it waits), then off.
      VrWait();
      bool wanted = VrWanted(), shown = VrActive();
      VrStop();
      Record(L"vr_wait", wanted && !VrWanted(),
             std::wstring(L"{\"wanted\":") + (wanted ? L"true" : L"false") + L",\"shown\":" +
                 (shown ? L"true" : L"false") + L",\"off_after_stop\":" + (VrWanted() ? L"false" : L"true") + L"}");
      Next(500);
      return;
    }
    case 24:  // VR: the laser (SteamVR's overlay mouse events) clicks and scrolls the page
#ifdef FLOAT_VR
      g.wv->NavigateToString(
          L"<!doctype html><meta charset=utf-8><body style='margin:0;height:3000px'>"
          L"<button id=b style='position:absolute;left:100px;top:80px;width:120px;height:60px'>VR</button>"
          L"<form id=f><input id=q value=old style='position:fixed;left:100px;top:200px;width:200px;height:40px'></form>"
          L"<script>window.__vr=[];for(const t of ['mousedown','mouseup','click'])"
          L"addEventListener(t,e=>{if(e.target.id==='b')__vr.push({t,x:e.clientX,y:e.clientY,trusted:e.isTrusted,on:e.target.id})},true);"
          L"f.onsubmit=e=>{e.preventDefault();window.__sub=q.value}</script>");
      Next(1500);
#else
      Record(L"vr_input", false, L"not built with FLOAT_VR", false);
      Record(L"vr_keyboard", false, L"not built with FLOAT_VR", false);
      g_step = 29;  // on to YouTube's service worker
      Next(100);
#endif
      return;
    case 25:
      Eval(L"devicePixelRatio", [](const std::wstring& r) {
        // The overlay's mouse coordinates are the page's pixels with 0,0 at the bottom left:
        // aim at the button's middle (CSS 160,110), pull the trigger, then one stick step down.
        float dpr = g_vrDpr = (float)wcstod(r.c_str(), nullptr);
        RECT c = WebViewRect();
        float x = 160 * dpr, y = (float)(c.bottom - c.top) - 110 * dpr;
        bool ok = VrTestPointer(300 /*VREvent_MouseMove*/, x, y, 0) &&
                  VrTestPointer(301 /*VREvent_MouseButtonDown*/, x, y, 0) &&
                  VrTestPointer(302 /*VREvent_MouseButtonUp*/, x, y, 0) &&
                  VrTestPointer(305 /*VREvent_ScrollDiscrete*/, 0, 0, -3);
        if (ok) return Next(1500);
        Record(L"vr_input", false, L"VrTestPointer refused the events, dpr " + r);
        g_step = 26;
        Next(100);
      });
      return;
    case 26:
      Eval(L"(()=>{const l=window.__vr||[],k=l.map(e=>e.t).join(),"
           L"at=l.every(e=>Math.abs(e.x-160)<=2&&Math.abs(e.y-110)<=2&&e.trusted&&e.on==='b');"
           L"return {pass:k==='mousedown,mouseup,click'&&at&&scrollY>=200,events:l,scrollY,dpr:devicePixelRatio}})()",
           [](const std::wstring& r) {
             Record(L"vr_input", Passed(r), r);
             Next(500);
           });
      return;
    case 27: {  // VR: a text field the laser clicks asks for SteamVR's keyboard; its text goes in, then Enter
      RECT c = WebViewRect();
      float x = 150 * g_vrDpr, y = (float)(c.bottom - c.top) - 220 * g_vrDpr;  // the fixed text field
      VrTestPointer(300, x, y, 0);
      VrTestPointer(301, x, y, 0);
      VrTestPointer(302, x, y, 0);
      Next(800);
      return;
    }
    case 28:
      g_vrKeyboard = VrTestKeyboard(L"lofi \"hip\" hop\\ \u2713");  // quotes, a backslash, not ASCII
      Next(1500);
      return;
    case 29:
      Eval(L"(()=>({pass:window.__sub==='lofi \"hip\" hop\\\\ \u2713',sub:window.__sub===undefined?null:window.__sub,"
           L"value:q.value,focused:document.activeElement&&document.activeElement.id}))()",
           [](const std::wstring& r) {
             Record(L"vr_keyboard", g_vrKeyboard == L"edit:1:old" && Passed(r), L"asked " + g_vrKeyboard + L" | " + r);
             Next(500);
           });
      return;
    case 30:  // YouTube's service worker: as in a profile from before, YouTube's own page may register it
      BlockYouTubeWorker(false);
      Next(500);
      return;
    case 31:
    case 37:
      g.wv->Navigate(L"https://www.youtube.com/?float=off");
      Next(12000);
      return;
    case 32:
    case 38:
      Eval(kSwList, [](const std::wstring& r) {
        if (g_step == 32) g_swPage = r;
        Next(1500);
      });
      return;
    case 33:
    case 39:
      Eval(L"window.__swr", [](const std::wstring& r) {
        (g_step == 33 ? g_swBefore : g_swAfter) = r;
        g_swReloads = SelfTestLightHomeReloads();
        g.wv->Navigate(kLightHome);
        Next(6000);
      });
      return;
    case 34:  // what that worker did to Float's light page (informational: YouTube decides)
      Eval(kLightShown, [](const std::wstring& r) {
        Record(L"youtube_worker_before", Passed(r),
               L"registered " + g_swBefore + L" on " + g_swPage + L", light page reloaded after a 404: " +
                   std::to_wstring(SelfTestLightHomeReloads() - g_swReloads) + L" | " + r,
               false);
        ClearYouTubeWorker([] { Next(300); });  // what Float does at every start
      });
      return;
    case 35:  // the registrations right after clearing
      Eval(kSwList, [](const std::wstring&) { Next(1000); });
      return;
    case 36:  // gone; and with Float's block, YouTube's page cannot register it again
      Eval(L"window.__swr", [](const std::wstring& r) {
        g_swCleared = r;
        BlockYouTubeWorker(true);
        Next(500);
      });
      return;
    case 40:
      Eval(kLightShown, [](const std::wstring& r) {
        int reloads = SelfTestLightHomeReloads() - g_swReloads;
        Record(L"youtube_no_worker", g_swCleared == L"[]" && g_swAfter == L"[]" && reloads == 0 && Passed(r),
               L"after clearing " + g_swCleared + L", after YouTube's page again " + g_swAfter +
                   L", light page reloaded after a 404: " + std::to_wstring(reloads) + L" | " + r);
        Next(500);
      });
      return;
    case 41:  // security (S-1 to S-4) on a plain https page Float serves itself
      g.wv->Navigate(L"https://float.example/selftest");
      Next(2500);
      return;
    case 42:  // S-1: the page's window.open (as it loaded) and a clicked file: link open nothing
      g_secDownloads = SelfTestSecurity().downloads;
      Click(110, kSecFile + 20);
      Next(1500);
      return;
    case 43:
      Eval(L"(()=>({pass:window.__s==='first'&&location.search==='',opened:window.__opened,href:location.href}))()",
           [](const std::wstring& r) {
             Record(L"security_new_window_dropped", Passed(r), r);
             Click(110, kSecAsk + 20);  // S-3: the page asks for camera, mic, notifications, location, clipboard
             Next(7000);
           });
      return;
    case 44:
      Eval(L"window.__s3||null", [](const std::wstring& r) {
        const SelfTestSecurityLog& log = SelfTestSecurity();
        auto has = [&](const wchar_t* s) { return r.find(s) != std::wstring::npos; };
        bool refused = has(L"\"secure\":true") && !has(L"\"allowed\"") && !has(L"\"granted\"");
        Record(L"security_permissions", refused && log.allowed.empty(),
               L"page " + r + L" | host asked " + std::to_wstring(log.asked) + L", allowed other than autoplay: [" +
                   log.allowed + L"]");
        Click(110, kSecDownload + 20);  // S-2: a download link
        Next(2500);
      });
      return;
    case 45: {
      const SelfTestSecurityLog& log = SelfTestSecurity();
      bool started = log.downloads == g_secDownloads + 1, onDisk = false;
      if (!log.downloadPath.empty()) onDisk = GetFileAttributesW(log.downloadPath.c_str()) != INVALID_FILE_ATTRIBUTES;
      Record(L"security_download_cancelled", started && !onDisk,
             L"downloads started " + std::to_wstring(log.downloads - g_secDownloads) + L", would be " +
                 log.downloadPath + (onDisk ? L" (on disk!)" : L" (not on disk)"));
      // S-4: no password saving, no autofill, no swipe back / forward
      ComPtr<ICoreWebView2Settings> s;
      g.wv->get_Settings(s.Put());
      BOOL pw = TRUE, fill = TRUE, swipe = TRUE;
      if (auto s4 = s.As<ICoreWebView2Settings4>()) {
        s4->get_IsPasswordAutosaveEnabled(&pw);
        s4->get_IsGeneralAutofillEnabled(&fill);
      }
      if (auto s6 = s.As<ICoreWebView2Settings6>()) s6->get_IsSwipeNavigationEnabled(&swipe);
      Record(L"security_settings", !pw && !fill && !swipe,
             std::wstring(L"password autosave ") + (pw ? L"on" : L"off") + L", autofill " + (fill ? L"on" : L"off") +
                 L", swipe navigation " + (swipe ? L"on" : L"off"));
      Click(110, kSecHttps + 20);  // S-1: a clicked https link with target=_blank: in this window
      Next(2500);
      return;
    }
    case 46:
      Eval(L"(()=>({pass:location.search==='?popup=1'&&window.__s===undefined,href:location.href}))()",
           [](const std::wstring& r) {
             Record(L"security_new_window_same", Passed(r), r);
             Next(500);
           });
      return;
    case 47:  // the update check, against the real GitHub releases (informational: network)
      UpdateCheckStart(0);
      Next(12000);
      return;
    case 48: {
      const std::wstring& st = UpdateStatus();
      bool answered = st.rfind(L"none", 0) == 0 || st.rfind(L"newer", 0) == 0;
      Record(L"update_check", answered,
             st + L" | build " FLOAT_VER_LABEL L", base '" FLOAT_BASE_TAG L"', repo " FLOAT_UPDATE_REPO, false);
      Next(500);
      return;
    }
    case 49: {  // V-4: out of the headset's sight the capture keeps its newest frame, uncopied
      std::wstring err;
      if (!VrCaptureTestStart(&err)) {
        Record(L"vr_out_of_sight", false, err.empty() ? L"not built with FLOAT_VR" : err, false);
        g_step = 52;
        Next(100);
        return;
      }
      Next(1500);  // the first frame, copied
      return;
    }
    case 50:
      g_vrSeen = VrCaptureTestResult();
      VrTestAway(true);
      // The page turns red while nobody looks.
      Eval(L"(()=>{const d=document.createElement('div');d.id='__vrRed';"
           L"d.style.cssText='position:fixed;inset:0;background:#f00;z-index:2147483647';"
           L"document.documentElement.appendChild(d);return 1})()",
           [](const std::wstring&) { Next(1500); });
      return;
    case 51:
      g_vrAway = VrCaptureTestResult();
      VrTestAway(false);
      Next(400);
      return;
    case 52: {
      std::wstring back = VrCaptureTestResult();
      VrStop();
      auto frames = [](const std::wstring& r) {
        size_t i = r.find(L"\"frames\":");
        return i == std::wstring::npos ? -1L : (long)wcstoul(r.c_str() + i + 9, nullptr, 10);
      };
      auto red = [](const std::wstring& r) { return r.find(L"\"center\":\"ffff0000\"") != std::wstring::npos; };
      // Away: not one copy, the old picture. Back: the kept (red) frame at once, the page unchanged since.
      bool pass = frames(g_vrSeen) > 0 && frames(g_vrAway) == frames(g_vrSeen) && !red(g_vrAway) &&
                  frames(back) > frames(g_vrAway) && red(back);
      Record(L"vr_out_of_sight", pass, L"seen " + g_vrSeen + L" | away " + g_vrAway + L" | back " + back);
      Eval(L"(()=>{const d=document.getElementById('__vrRed');if(d)d.remove()})()",
           [](const std::wstring&) { Next(300); });
      return;
    }
    case 53:  // V-3f: the system's Japanese IME (informational: a machine may not have Japanese)
      VrTestKanjiStart(L"ねこ");
      Next(3000);
      return;
    case 54: {
      std::wstring r = VrTestKanjiResult();
      Record(L"vr_kanji", r.find(L"\"candidates\":[\"") != std::wstring::npos, r, false);
      Next(100);
      return;
    }
    case 55: {  // G-1: FloatVR keeps its window off the screens while in VR; the capture must still get its frames
      std::wstring err;
      if (!VrCaptureTestStart(&err)) {
        Record(L"vr_capture_offscreen", false, err.empty() ? L"not built with FLOAT_VR" : err, false);
        g_step = 58;
        Next(100);
        return;
      }
      GetWindowRect(g.hwnd, &g_vrOnScreen);
      int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
      SetWindowPos(g.hwnd, nullptr, right + 500, g_vrOnScreen.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      Next(1500);
      return;
    }
    case 56:
      g_vrSeen = VrCaptureTestResult();
      // The page turns green while the window is off the screens.
      Eval(L"(()=>{const d=document.createElement('div');d.id='__vrGreen';"
           L"d.style.cssText='position:fixed;inset:0;background:#00c800;z-index:2147483647';"
           L"document.documentElement.appendChild(d);return 1})()",
           [](const std::wstring&) { Next(1500); });
      return;
    case 57: {
      std::wstring after = VrCaptureTestResult();
      RECT r{};
      GetWindowRect(g.hwnd, &r);
      bool off = !MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
      VrStop();
      SetWindowPos(g.hwnd, nullptr, g_vrOnScreen.left, g_vrOnScreen.top, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      auto frames = [](const std::wstring& x) {
        size_t i = x.find(L"\"frames\":");
        return i == std::wstring::npos ? -1L : (long)wcstoul(x.c_str() + i + 9, nullptr, 10);
      };
      bool green = after.find(L"\"center\":\"ff00c800\"") != std::wstring::npos;
      Record(L"vr_capture_offscreen", off && frames(after) > frames(g_vrSeen) && green,
             std::wstring(off ? L"off the screens" : L"on a screen (moved back?)") + L" at x " +
                 std::to_wstring(r.left) + L" | before " + g_vrSeen + L" | green " + after,
             false);
      Eval(L"(()=>{const d=document.getElementById('__vrGreen');if(d)d.remove()})()",
           [](const std::wstring&) { Next(300); });
      return;
    }
    case 58: {
      // #11: Windows ending the session sends no WM_CLOSE; the settings are saved then.
      int before = ConfigSaves();
      SendMessageW(g.hwnd, WM_ENDSESSION, FALSE, 0);  // a shutdown called off: nothing
      int cancelled = ConfigSaves() - before;
      SendMessageW(g.hwnd, WM_ENDSESSION, TRUE, ENDSESSION_LOGOFF);
      int ended = ConfigSaves() - before - cancelled;
      Record(L"config_saved_at_session_end", cancelled == 0 && ended == 1,
             L"saves: " + std::to_wstring(cancelled) + L" when called off, " + std::to_wstring(ended) + L" when ending");
      {  // #12: in the bottom-right corner, at the start-up gap; dragging a side keeps it there
        bool lock = g.cfg.aspectLock;
        g.cfg.aspectLock = true;
        MoveToCorner(3);
        RECT before{};
        GetWindowRect(g.hwnd, &before);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        int gap = MulDiv(16, (int)g.dpi, 96);
        bool corner = before.right == mi.rcWork.right - gap && before.bottom == mi.rcWork.bottom - gap;
        SendMessageW(g.hwnd, WM_ENTERSIZEMOVE, 0, 0);
        RECT left = before, top = before;
        left.left -= 80;  // the left side dragged out
        SendMessageW(g.hwnd, WM_SIZING, WMSZ_LEFT, reinterpret_cast<LPARAM>(&left));
        top.top -= 45;  // the top side dragged up
        SendMessageW(g.hwnd, WM_SIZING, WMSZ_TOP, reinterpret_cast<LPARAM>(&top));
        SendMessageW(g.hwnd, WM_EXITSIZEMOVE, 0, 0);
        g.cfg.aspectLock = lock;
        bool kept = left.bottom == before.bottom && left.top < before.top &&
                    top.right == before.right && top.left < before.left;
        auto rect = [](const RECT& r) {
          return std::to_wstring(r.left) + L"," + std::to_wstring(r.top) + L"-" +
                 std::to_wstring(r.right) + L"," + std::to_wstring(r.bottom);
        };
        Record(L"aspect_sizing_keeps_corner", corner && kept,
               L"window " + rect(before) + L" in work area " + rect(mi.rcWork) + L" (gap " + std::to_wstring(gap) +
                   L") | left side dragged: " + rect(left) + L" | top side dragged: " + rect(top));
      }
      {  // #12: an empty Float.ini made by hand gets the BOM; one with settings is left as it is
        wchar_t dir[MAX_PATH];
        DWORD n = GetTempPathW(MAX_PATH, dir);
        std::wstring base(dir, n > 0 && n < MAX_PATH ? n : 0);
        std::wstring empty = base + L"float-selftest-empty.ini", full = base + L"float-selftest-full.ini";
        auto put = [](const std::wstring& p, const std::string& bytes) {
          HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
          if (f == INVALID_HANDLE_VALUE) return;
          DWORD w = 0;
          if (!bytes.empty()) WriteFile(f, bytes.data(), (DWORD)bytes.size(), &w, nullptr);
          CloseHandle(f);
        };
        auto get = [](const std::wstring& p) {
          std::string out(64, '\0');
          HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
          DWORD r = 0;
          if (f != INVALID_HANDLE_VALUE) {
            ReadFile(f, &out[0], (DWORD)out.size(), &r, nullptr);
            CloseHandle(f);
          }
          out.resize(r);
          return out;
        };
        put(empty, "");
        put(full, "[Float]\r\n");
        EnsureUnicodeIni(empty);
        EnsureUnicodeIni(full);
        std::string e = get(empty), f = get(full);
        DeleteFileW(empty.c_str());
        DeleteFileW(full.c_str());
        Record(L"ini_bom_for_empty_file", e == "\xFF\xFE" && f == "[Float]\r\n",
               L"empty file -> " + std::to_wstring(e.size()) + L" bytes" +
                   (e.size() >= 2 && (unsigned char)e[0] == 0xFF && (unsigned char)e[1] == 0xFE ? L" (BOM)" : L"") +
                   L", file with settings -> " + std::to_wstring(f.size()) + L" bytes");
      }
      NavigateHome();  // #10: start page -> player page, which then asks for the watch page
      Next(2500);
      return;
    }
    case 59:
      g_ytBefore = g.url;
      Navigate(L"https://youtu.be/aqz-KE-bpKQ");
      Next(4000);
      return;
    case 60:
      Eval(L"history.length", [](const std::wstring& r) {
        g_ytLength = r;
        g_ytPlayer = g.url;
        Eval(L"window.chrome.webview.postMessage('yt:watch:test'),1", [](const std::wstring&) { Next(5000); });
      });
      return;
    case 61:
      Eval(L"history.length", [](const std::wstring& r) {
        g_ytWatch = g.url + L" (history " + g_ytLength + L" -> " + r + L")";
        g_ytWatched = r == g_ytLength && g.url.rfind(L"https://www.youtube.com/watch?v=aqz-KE-bpKQ", 0) == 0;
        GoBack();
        Next(2500);
      });
      return;
    case 62: {
      // The watch page took the player's place: Back goes to the start page, not
      // to the player, which would fail and open the watch page again.
      bool back = g.url == g_ytBefore;
      Record(L"youtube_watch_replaces_player", g_ytWatched && back,
             g_ytPlayer + L" -> " + g_ytWatch + L" -> back: " + g.url + (back ? L"" : L" (expected " + g_ytBefore + L")"));
#ifdef FLOAT_VR
      // #7: the laser's trigger pulled on a box: a shaking hand still clicks, a real move drags.
      g.wv->NavigateToString(
          L"<!doctype html><meta charset=utf-8><body style='margin:0;height:600px'>"
          L"<div id=b style='position:absolute;left:100px;top:80px;width:120px;height:60px;background:#888'></div>"
          L"<script>window.__ev=[];for(const t of ['mousedown','mouseup','click','mousemove','contextmenu'])"
          L"addEventListener(t,e=>{if(t==='mousemove'&&!e.buttons)return;"
          L"__ev.push(t+(e.button||'')+'@'+e.clientX+','+e.clientY+(e.target.id?'#'+e.target.id:''))},true)</script>");
      Next(1500);
#else
      Record(L"vr_click_slop", false, L"not built with FLOAT_VR", false);
      Finish();
#endif
      return;
    }
#ifdef FLOAT_VR
    case 63:
      Eval(L"devicePixelRatio", [](const std::wstring& r) {
        g_vrDpr = (float)wcstod(r.c_str(), nullptr);
        Laser(300, 160, 110);
        Laser(301, 160, 110);  // the trigger pulled ...
        Next(300);
      });
      return;
    case 64:
      Laser(300, 166, 113);  // ... the hand shakes 7 px, past the first 150 ms ...
      Laser(302, 166, 113);  // ... and lets go: a click where it was pulled
      Next(400);
      return;
    case 65:
      Eval(L"(()=>{const l=__ev.join(' ');__ev=[];return l})()", [](const std::wstring& r) {
        g_slopShake = r;
        Laser(301, 160, 110);  // pulling the trigger jerks the hand 70 px at once: still a click
        Laser(300, 230, 110);
        Laser(302, 230, 110);
        Next(400);
      });
      return;
    case 66:
      Eval(L"(()=>{const l=__ev.join(' ');__ev=[];return l})()", [](const std::wstring& r) {
        g_slopJerk = r;
        Laser(300, 160, 110);
        Laser(301, 160, 110);
        Next(300);
      });
      return;
    case 67:
      Laser(300, 230, 110);  // moved 70 px after the first 150 ms: a drag from where it was pulled
      Laser(300, 240, 110);  // (the page may get the two moves as one)
      Laser(302, 240, 110);
      Next(400);
      return;
    case 68:
      Eval(L"(()=>{const l=__ev.join(' ');__ev=[];return l})()", [](const std::wstring& r) {
        auto has = [](const std::wstring& l, const wchar_t* x) { return l.find(x) != std::wstring::npos; };
        auto click = [&](const std::wstring& l) {
          return has(l, L"mousedown@160,110#b mouseup@160,110#b click@160,110#b") && !has(l, L"mousemove");
        };
        bool drag = has(r, L"mousedown@160,110#b mousemove@2") && has(r, L"mouseup@240,110") &&
                    !has(r, L"click@240,110#b");
        Record(L"vr_click_slop", click(g_slopShake) && click(g_slopJerk) && drag,
               L"shaken: " + g_slopShake + L" | jerked: " + g_slopJerk + L" | dragged: " + r);
        // #8: the trigger held still is a right click; the page's menu, not Float's on the PC's screen.
        g_menuAsks = 0;
        g_menuQuiet = true;
        Laser(300, 160, 110);
        Laser(301, 160, 110);
        Next(800);
      });
      return;
    case 69:
      Laser(300, 163, 111);  // 0.8 s later, within the slop: the right click went first
      Laser(302, 163, 111);  // letting go sends nothing more
      Next(600);
      return;
    case 70:
      Eval(L"(()=>{const l=__ev.join(' ');__ev=[];return l})()", [](const std::wstring& r) {
        auto has = [&](const wchar_t* x) { return r.find(x) != std::wstring::npos; };
        bool right = has(L"mousedown2@160,110#b") && has(L"mouseup2@160,110#b") && has(L"contextmenu2@160,110#b");
        bool left = has(L"mousedown@") || has(L"click@") || has(L"mousemove");
        g_menuQuiet = false;
        Record(L"vr_long_press_right_click", right && !left && g_menuAsks == 0,
               r + L" | Float's menu asked " + std::to_wstring(g_menuAsks) + L" times");
        // #9: Float's menu in VR: what VR needs of the PC's menu; its items act.
        g_vrMenu = VrTestMenu(-1);
        g_vrMuted = g.muted;
        g_vrOpacity = g.cfg.opacity;
        std::vector<std::wstring> names;
        for (size_t a = 0, b; a <= g_vrMenu.size(); a = b + 1) {
          b = g_vrMenu.find(L'|', a);
          if (b == std::wstring::npos) b = g_vrMenu.size();
          names.push_back(g_vrMenu.substr(a, b - a));
        }
        auto at = [&](const wchar_t* start) {
          for (size_t i = 0; i < names.size(); ++i)
            if (names[i].rfind(start, 0) == 0) return (int)i;
          return -1;
        };
        g_vrMenuOk = at(L"進む") >= 0 && at(L"再読み込み") >= 0 && at(L"ホーム") >= 0 && at(L"ミュート") >= 0 &&
                     at(L"薄く") >= 0 && at(L"濃く") >= 0 && at(L"Discord を開く") >= 0 && at(L"閉じる") >= 0;
        VrTestMenu(at(L"ミュート"));  // posted, as from the PC's menu
        VrTestMenu(at(L"薄く"));      // at once: the window's opacity, the overlay's with it
        g_vrFainter = g.cfg.opacity;
        g_vrClose = VrTestMenu(at(L"閉じる"));  // once: it asks for a second press, nothing closes
        Next(500);
      });
      return;
    case 71: {
      bool muted = g.muted != g_vrMuted, fainter = g_vrFainter == std::max(20, g_vrOpacity - 10);
      bool asks = g_vrClose.find(L"もう一度で閉じる") != std::wstring::npos;
      SetMuted(g_vrMuted);
      SetOpacity(g_vrOpacity);
      Record(L"vr_menu", g_vrMenuOk && muted && fainter && asks,
             L"items: " + g_vrMenu + L" | mute " + (muted ? L"toggled" : L"not toggled") + L", opacity " +
                 std::to_wstring(g_vrOpacity) + L" -> " + std::to_wstring(g_vrFainter) + L" | after close once: " +
                 g_vrClose);
      Finish();
      return;
    }
#endif
  }
}

// ---- --memtest <dir> URL: playback memory benchmark -----------------------
// Start page -> URL -> wait until a <video> plays -> fit mode -> 10 s warm-up
// -> 30 samples, 1 s apart -> memtest.json. With --minutes N: one sample every
// 10 s for N minutes, each with the video's buffer, for memory that grows slowly.
namespace mt {

int phase = 0;  // 1 start page loading, 2 shown, 3 URL loading, 4 waiting for playback, 5 sampling
int polls = 0;
bool playing = false;
std::vector<Snapshot> samples;
std::vector<ULONGLONG> times;
std::vector<std::wstring> probes;  // --minutes: the video's state at each sample (kProbeJs)
std::vector<bool> lowAt;           // memory target LOW at each sample
unsigned fittedSamples = 0, lowMemorySamples = 0;

bool Long() { return g.testMinutes > 0; }

// --with-discord: what the Discord window said when it started (its WebView2: "ok", or why not).
std::wstring DiscordPeerJson() {
  std::wstring r = ReadUtf8(g.selftestDir + L"\\peer.json");
  while (!r.empty() && (r.back() == L'\n' || r.back() == L'\r')) r.pop_back();
  return r.empty() ? JsonStr(L"no peer.json") : r;
}
std::wstring vrError;  // --vr-capture: why the capture did not start

const wchar_t kPlayJs[] =
    L"(()=>{const vs=[...document.querySelectorAll('video')];"
    L"const v=vs.find(v=>!v.paused&&v.readyState>=2)||vs[0];"
    L"const text=()=>(document.body&&document.body.innerText||'').replace(/\\s+/g,' ').slice(0,200);"
    L"if(!v)return {playing:false,videos:0,title:document.title.slice(0,60),text:text()};"
    L"const q=v.getVideoPlaybackQuality?v.getVideoPlaybackQuality():{};"
    L"return {playing:!v.paused&&v.readyState>=2&&v.currentTime>0.5,t:Math.round(v.currentTime*10)/10,"
    L"w:v.videoWidth,h:v.videoHeight,dropped:q.droppedVideoFrames,frames:q.totalVideoFrames,"
    L"title:document.title.slice(0,60),text:v.paused||v.readyState<2?text():'',"
    L"diag:v.paused||v.readyState<2?{videos:vs.map(x=>[x.clientWidth,x.clientHeight,x.paused,x.readyState,"
    L"Math.round(x.currentTime*10)/10,x.muted,(x.currentSrc||'').slice(0,40)].join(' ')),"
    L"frames:[...document.querySelectorAll('iframe')].map(f=>(f.src||'').split('?')[0].slice(0,60)),"
    L"center:(document.elementFromPoint(innerWidth/2,innerHeight/2)||{}).outerHTML?.slice(0,160),"
    L"buttons:[...document.querySelectorAll('button,[role=button]')].map(b=>(b.getAttribute('aria-label')"
    L"||b.title||b.className||'').toString().slice(0,30)).slice(0,15)}:undefined,"
    L"heapMB:performance.memory?Math.round(performance.memory.usedJSHeapSize/1048576):null,"
    L"nodes:document.getElementsByTagName('*').length,canvases:document.getElementsByTagName('canvas').length,"
    L"bufferedS:v.buffered.length?Math.round(v.buffered.end(v.buffered.length-1)-v.currentTime):0,"
    L"src:v.srcObject?'object':(v.src||'').split(':')[0],"
    L"progress:(()=>{const s=window.__mtStart,f=q.totalVideoFrames||0;return s?(s.v===v?f-s.f:f):null})(),"
    L"switched:!!(window.__mtStart&&window.__mtStart.v!==v),"
    L"mime:((performance.getEntriesByType('resource').map(e=>e.name)"
    L".filter(n=>/[?&]mime=video/.test(n)).pop()||'').match(/[?&]mime=([^&]*)/)||[])[1]}})()";

// Start of sampling: which video plays and how many frames it has shown, so
// that Finish can tell playback that kept going from playback that stalled
// with the element still "playing" (paused=false, readyState=2).
const wchar_t kMarkJs[] =
    L"(()=>{const vs=[...document.querySelectorAll('video')];"
    L"const v=vs.find(v=>!v.paused&&v.readyState>=2)||vs[0];if(!v)return;"
    L"const q=v.getVideoPlaybackQuality?v.getVideoPlaybackQuality():{};"
    L"window.__mtStart={v,f:q.totalVideoFrames||0};})()";
const int kMinProgressFrames = 150;  // ~5 s of video over the 30 s of samples

// --minutes: what the page holds for the video at each sample. behind_s is
// played video still buffered (a player or the browser removes it, or not),
// ahead_s what is buffered past the playhead.
const wchar_t kProbeJs[] =
    L"(()=>{const vs=[...document.querySelectorAll('video')];"
    L"const v=vs.find(v=>!v.paused&&v.readyState>=2)||vs[0];if(!v)return null;"
    L"const b=v.buffered,t=v.currentTime;let behind=0,ahead=0,all=0;"
    L"for(let i=0;i<b.length;i++){const s=b.start(i),e=b.end(i);all+=e-s;"
    L"behind+=Math.max(0,Math.min(e,t)-s);if(s<=t+0.5&&e>t)ahead=e-t;}"
    L"const q=v.getVideoPlaybackQuality?v.getVideoPlaybackQuality():{};"
    L"return {t:Math.round(t),paused:v.paused,ended:v.ended,buffered_s:Math.round(all),"
    L"behind_s:Math.round(behind),ahead_s:Math.round(ahead),ranges:b.length,"
    L"frames:q.totalVideoFrames||0,dropped:q.droppedVideoFrames||0,h:v.videoHeight,"
    L"heap_mb:performance.memory?Math.round(performance.memory.usedJSHeapSize/1048576):null,"
    L"nodes:document.getElementsByTagName('*').length}})()";

// Like a user pressing play: the largest video on the page, if paused.
const wchar_t kKickJs[] =
    L"(()=>{const vs=[...document.querySelectorAll('video')].sort((a,b)=>"
    L"b.clientWidth*b.clientHeight-a.clientWidth*a.clientHeight);"
    L"if(vs[0]&&vs[0].paused)vs[0].play().catch(()=>{});"
    L"else if(!vs.length){const b=document.querySelector("
    L"'[aria-label*=\"play\" i],[title*=\"play\" i],[class*=\"play\" i] button,button[class*=\"play\" i]');"
    L"if(b)b.click();}})()";

// If play() was not enough: a real click (with user activation) in the
// middle of the largest video, or of the page.
const wchar_t kCenterJs[] =
    L"(()=>{const v=[...document.querySelectorAll('video')].sort((a,b)=>"
    L"b.clientWidth*b.clientHeight-a.clientWidth*a.clientHeight)[0];"
    L"const r=v&&v.clientWidth?v.getBoundingClientRect():{left:0,top:0,width:innerWidth,height:innerHeight};"
    L"return Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2)})()";

// --page: what a browsing page holds and does (hover previews, ads).
const wchar_t kPageJs[] =
    L"(()=>{const vs=[...document.querySelectorAll('video')];"
    L"const ad='ytd-ad-slot-renderer,ytd-in-feed-ad-layout-renderer,ytd-display-ad-renderer,"
    L"ytd-promoted-video-renderer,ytd-promoted-sparkles-web-renderer,ytd-banner-promo-renderer,"
    L"#masthead-ad,ytd-statement-banner-renderer,ytd-merch-shelf-renderer';"
    L"const shown=e=>e.getClientRects().length>0&&getComputedStyle(e).display!=='none';"
    L"return {playing:false,title:document.title.slice(0,60),"
    L"heapMB:performance.memory?Math.round(performance.memory.usedJSHeapSize/1048576):null,"
    L"nodes:document.getElementsByTagName('*').length,imgs:document.images.length,"
    L"videos:vs.length,videosWithSrc:vs.filter(v=>v.currentSrc).length,"
    L"videosPlayed:vs.filter(v=>v.played&&v.played.length).length,"
    L"ads:document.querySelectorAll(ad).length,adsShown:[...document.querySelectorAll(ad)].filter(shown).length,"
    L"shorts:[...document.querySelectorAll('ytd-reel-shelf-renderer,ytd-rich-shelf-renderer[is-shorts]')].filter(shown).length,"
    L"requests:performance.getEntriesByType('resource').length,"
    L"floatItems:document.querySelectorAll('[data-float-item]').length,"
    L"note:((document.querySelector('.note')||{}).textContent||'').slice(0,80),"
    L"hovered:window.__mtHovered||0}})()";

// The center of the n-th thumbnail in view (YouTube), for a mouse hover.
const wchar_t kThumbJs[] =
    L"(n=>{const t=[...document.querySelectorAll('ytd-thumbnail,yt-thumbnail-view-model,a#thumbnail,[data-float-item] .t')]"
    L".map(e=>{const r=e.getBoundingClientRect(),l=Math.max(r.left,0),t=Math.max(r.top,0);"
    L"return {left:l,top:t,width:Math.min(r.right,innerWidth)-l,height:Math.min(r.bottom,innerHeight)-t}})"
    L".filter(r=>r.width>40&&r.height>30);if(!t.length)return '';"
    L"const r=t[n%t.length];window.__mtHovered=(window.__mtHovered||0)+1;"
    L"return Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2)})";

void Tick(UINT ms) { SetTimer(g.hwnd, kStepTimer, ms, nullptr); }

// The player page holds the video in YouTube's embed, a cross-origin iframe:
// scripts that look at the video must run in that frame, not the top document.
ComPtr<ICoreWebView2Frame2> embedFrame;

void WatchFrames() {
  if (!g.wv) return;
  auto wv4 = g.wv.As<ICoreWebView2_4>();
  if (!wv4) return;
  EventRegistrationToken t;
  wv4->add_FrameCreated(
      Callback<ICoreWebView2FrameCreatedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* a) -> HRESULT {
            ComPtr<ICoreWebView2Frame> f;
            if (FAILED(a->get_Frame(f.Put())) || !f) return S_OK;
            if (auto f2 = f.As<ICoreWebView2Frame2>()) {
              embedFrame = f2;  // the player page has one iframe: the latest is the embed
              EventRegistrationToken d;
              f->add_Destroyed(Callback<ICoreWebView2FrameDestroyedEventHandler>(
                                   [raw = f2.Get()](ICoreWebView2Frame*, IUnknown*) -> HRESULT {
                                     if (embedFrame.Get() == raw) embedFrame.Reset();
                                     return S_OK;
                                   }).Get(),
                               &d);
            }
            return S_OK;
          }).Get(),
      &t);
}

// Eval in the frame that holds the video: the embed on the player page, else the top document.
void VideoEval(const wchar_t* js, std::function<void(const std::wstring&)> cb) {
  if (!embedFrame || !IsPlayerUrl(g.url)) return Eval(js, cb);
  HRESULT hr = embedFrame->ExecuteScript(
      js, Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
              [cb](HRESULT hr, LPCWSTR r) -> HRESULT {
                cb(SUCCEEDED(hr) && r ? std::wstring(r) : L"null");
                return S_OK;
              }).Get());
  if (FAILED(hr)) Eval(js, cb);
}

std::wstring Stats(SIZE_T Snapshot::*field) {
  std::vector<SIZE_T> v;
  for (const auto& s : samples) v.push_back(s.*field);
  std::sort(v.begin(), v.end());
  if (v.empty()) return L"null";
  return L"{\"min\": " + Mb(v.front()) + L", \"median\": " + Mb(v[v.size() / 2]) +
         L", \"max\": " + Mb(v.back()) + L"}";
}

// Every sample: the totals, the same per process type (renderers summed:
// the page and its cross-site frames), the memory target and, with
// --minutes, the video's buffer.
std::wstring SeriesJson() {
  std::wstring o = L"[";
  for (size_t i = 0; i < samples.size(); ++i) {
    const Snapshot& s = samples[i];
    struct Sum { std::wstring type; int n = 0; SIZE_T ws = 0, pws = 0, commit = 0; };
    std::vector<Sum> types;
    for (const auto& p : s.procs) {
      auto it = std::find_if(types.begin(), types.end(), [&](const Sum& t) { return t.type == p.type; });
      if (it == types.end()) it = types.insert(types.end(), Sum{p.type});
      ++it->n;
      it->ws += p.ws;
      it->pws += p.pws;
      it->commit += p.commit;
    }
    o += (i ? L",\n    " : L"\n    ") + std::wstring(L"{\"t_s\": ") +
         std::to_wstring((times[i] - times.front()) / 1000) + L", \"low\": " +
         (lowAt[i] ? L"true" : L"false") + L", \"ws_mb\": " + Mb(s.ws) + L", \"private_ws_mb\": " +
         Mb(s.pws) + L", \"commit_mb\": " + Mb(s.commit) + L", \"types\": {";
    for (size_t k = 0; k < types.size(); ++k)
      o += (k ? L", " : L"") + JsonStr(types[k].type) + L": {\"n\": " + std::to_wstring(types[k].n) +
           L", \"ws_mb\": " + Mb(types[k].ws) + L", \"private_ws_mb\": " + Mb(types[k].pws) +
           L", \"commit_mb\": " + Mb(types[k].commit) + L"}";
    o += L"}";
    if (i < probes.size() && !probes[i].empty()) o += L", \"video\": " + probes[i];
    o += L"}";
  }
  return o + L"\n  ]";
}

// Average CPU of the whole process tree over the sampling window, in % of one core.
double CpuPercent() {
  if (samples.size() < 2) return -1;
  const Snapshot &a = samples.front(), &b = samples.back();
  ULONGLONG used = 0;
  for (const auto& pb : b.procs)
    for (const auto& pa : a.procs)
      if (pa.pid == pb.pid && pb.cpu >= pa.cpu) used += pb.cpu - pa.cpu;
  double wallMs = (double)(times.back() - times.front());
  return wallMs > 0 ? used / 10000.0 / wallMs * 100.0 : -1;
}

// The machine the numbers come from: OS build, CPUs, RAM, GPU adapters.
std::wstring MachineJson() {
  OSVERSIONINFOW os{};
  os.dwOSVersionInfoSize = sizeof(os);
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  if (auto f = reinterpret_cast<RtlGetVersionFn>(
          reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))))
    f(&os);
  SYSTEM_INFO si{};
  GetNativeSystemInfo(&si);
  MEMORYSTATUSEX ms{};
  ms.dwLength = sizeof(ms);
  GlobalMemoryStatusEx(&ms);
  std::wstring gpus;
  DISPLAY_DEVICEW dd{};
  dd.cb = sizeof(dd);
  for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
    std::wstring name = dd.DeviceString;
    if (!name.empty() && gpus.find(JsonStr(name)) == std::wstring::npos)
      gpus += (gpus.empty() ? L"" : L", ") + JsonStr(name);
    dd.cb = sizeof(dd);
  }
  wchar_t ram[32];
  swprintf(ram, 32, L"%.1f", ms.ullTotalPhys / 1073741824.0);
  return L"{\"os\": \"" + std::to_wstring(os.dwMajorVersion) + L"." + std::to_wstring(os.dwMinorVersion) +
         L"." + std::to_wstring(os.dwBuildNumber) + L"\", \"cpus\": " +
         std::to_wstring(si.dwNumberOfProcessors) + L", \"ram_gb\": " + ram + L", \"gpus\": [" + gpus +
         L"], \"dpi\": " + std::to_wstring(g.dpi) + L"}";
}

// DevTools protocol on the top document's renderer.
void Cdp(const wchar_t* method, const wchar_t* params, std::function<void(const std::wstring&)> cb) {
  HRESULT hr = g.wv->CallDevToolsProtocolMethod(
      method, params,
      Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
          [cb](HRESULT hr, LPCWSTR r) -> HRESULT {
            cb(SUCCEEDED(hr) && r ? std::wstring(r) : L"null");
            return S_OK;
          }).Get());
  if (FAILED(hr)) cb(L"null");
}

// Moves the mouse onto the n-th visible thumbnail (as a user browsing would).
void HoverThumbnail(int n) {
  std::wstring js = std::wstring(kThumbJs) + L"(" + std::to_wstring(n) + L")";
  Eval(js.c_str(), [](const std::wstring& r) {
    int x = 0, y = 0;
    if (swscanf(r.c_str(), L"\"%d,%d\"", &x, &y) != 2) return;
    wchar_t move[128];
    swprintf(move, 128, L"{\"type\":\"mouseMoved\",\"x\":%d,\"y\":%d}", x, y);
    Cdp(L"Input.dispatchMouseEvent", move, [](const std::wstring&) {});
  });
}

void ClickCenter() {
  Eval(kCenterJs, [](const std::wstring& r) {
    int x = 0, y = 0;
    if (swscanf(r.c_str(), L"\"%d,%d\"", &x, &y) != 2) return;
    wchar_t down[160], up[160];
    swprintf(down, 160, L"{\"type\":\"mousePressed\",\"x\":%d,\"y\":%d,\"button\":\"left\",\"clickCount\":1}", x, y);
    swprintf(up, 160, L"{\"type\":\"mouseReleased\",\"x\":%d,\"y\":%d,\"button\":\"left\",\"clickCount\":1}", x, y);
    std::wstring u = up;
    Cdp(L"Input.dispatchMouseEvent", down, [u](const std::wstring&) {
      Cdp(L"Input.dispatchMouseEvent", u.c_str(), [](const std::wstring&) {});
    });
  });
}

// Performance.getMetrics at the start and end of sampling: how busy the
// page's main thread was (script, layout, style; all tasks) in % of the time.
std::wstring metricsStart, metricsEnd;

double Metric(const std::wstring& m, const wchar_t* name) {
  size_t p = m.find(std::wstring(L"\"name\":\"") + name + L"\"");
  if (p == std::wstring::npos) return -1;
  p = m.find(L"\"value\":", p);
  return p == std::wstring::npos ? -1 : wcstod(m.c_str() + p + 8, nullptr);
}

std::wstring PageMainJson() {
  double wall = Metric(metricsEnd, L"Timestamp") - Metric(metricsStart, L"Timestamp");
  if (wall <= 0) return L"null";
  std::wstring out = L"{";
  const wchar_t* names[][2] = {{L"task", L"TaskDuration"}, {L"script", L"ScriptDuration"},
                               {L"layout", L"LayoutDuration"}, {L"style", L"RecalcStyleDuration"}};
  for (auto& n : names) {
    wchar_t v[48];
    swprintf(v, 48, L"\"%ls_pct\": %.1f, ", n[0],
             (Metric(metricsEnd, n[1]) - Metric(metricsStart, n[1])) / wall * 100.0);
    out += v;
  }
  wchar_t v[96];
  swprintf(v, 96, L"\"layouts\": %.0f, \"style_recalcs\": %.0f}",
           Metric(metricsEnd, L"LayoutCount") - Metric(metricsStart, L"LayoutCount"),
           Metric(metricsEnd, L"RecalcStyleCount") - Metric(metricsStart, L"RecalcStyleCount"));
  return out + v;
}

void Finish(const std::wstring& play) {
  KillTimer(g.hwnd, kStepTimer);
  KillTimer(g.hwnd, kWatchdogTimer);
  CoStr ver;
  if (g.env) g.env->get_BrowserVersionString(ver.Put());
  wchar_t cpu[32];
  swprintf(cpu, 32, L"%.1f", CpuPercent());
  std::wstring json =
      L"{\n  \"runtime\": " + JsonStr(ver.Get()) + L",\n  \"machine\": " + MachineJson() +
      L",\n  \"url\": " + JsonStr(g.startUrl) +
      L",\n  \"args\": " + JsonStr(BrowserArguments()) +
      L",\n  \"trim_in_fit\": " + (g.cfg.trimInFit ? L"true" : L"false") +
      L",\n  \"trimmed\": " + (g.trimNow ? L"true" : L"false") +
      L",\n  \"hw_decode_only\": " + (g.cfg.hwDecodeOnly ? L"true" : L"false") +
      L",\n  \"strict_tracking\": " + (g.cfg.strictTracking ? L"true" : L"false") +
      L",\n  \"buffer_ahead_s\": " + std::to_wstring(g.cfg.bufferAhead) +
      L",\n  \"max_video_height\": " + std::to_wstring(g.cfg.maxVideoHeight) +
      L",\n  \"playing\": " + (playing ? L"true" : L"false") + L",\n  \"playback\": " + play +
      L",\n  \"samples\": " + std::to_wstring(samples.size()) + L",\n  \"cpu_percent\": " + cpu +
      L",\n  \"fitted_samples\": " + std::to_wstring(fittedSamples) +
      L",\n  \"low_memory_samples\": " + std::to_wstring(lowMemorySamples) +
      L",\n  \"ws_mb\": " + Stats(&Snapshot::ws) + L",\n  \"private_ws_mb\": " +
      Stats(&Snapshot::pws) + L",\n  \"commit_mb\": " + Stats(&Snapshot::commit) +
      L",\n  \"page_main\": " + PageMainJson() +
      L",\n  \"minutes\": " + std::to_wstring(g.testMinutes) +
      L",\n  \"vr_capture\": " + (!g.testVrCapture ? L"null" : vrError.empty() ? VrCaptureTestResult() : JsonStr(vrError)) +
      L",\n  \"discord_window\": " + (!g.testWithDiscord ? std::wstring(L"null") : DiscordPeerJson()) +
      L",\n  \"last\": " + (samples.empty() ? L"null"
                                    : SnapshotJson(samples.back(), &samples.front(),
                                                   times.back() - times.front())) +
      L",\n  \"series\": " + SeriesJson() + L"\n}\n";
  WriteUtf8(g.selftestDir + L"\\memtest.json", json);
  if (g.testVrCapture) VrStop();
  if (g_snapshotPeer) {  // the Discord window: closed with this one
    if (HWND d = FindWindowW(kDiscordClass, nullptr)) PostMessageW(d, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(g_snapshotPeer, 10000) == WAIT_TIMEOUT) TerminateProcess(g_snapshotPeer, 9);
    CloseHandle(g_snapshotPeer);
    g_snapshotPeer = nullptr;
  }
  g_selftestExit = playing ? 0 : 3;
  PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
}

void Done();

void Step() {
  switch (phase) {
    case 2:
      phase = 3;
      Navigate(g.startUrl);
      return;
    case 4:
      if (g.testPage) {  // a browsing page: let it settle, then sample as it is
        phase = 5;
        if (g.testBackground) {  // the user went back to another window
          PostMessageW(g.hwnd, WM_ACTIVATE, WA_INACTIVE, 0);
          return Tick(25000);
        }
        Tick(10000);
        return;
      }
      VideoEval(kPlayJs, [](const std::wstring& r) {
        playing = r.find(L"\"playing\":true") != std::wstring::npos;
        if (!playing && ++polls == 8) VideoEval(kKickJs, [](const std::wstring&) {});  // a player that waits for a click
        if (!playing && polls == 14) ClickCenter();
        if (!playing && polls < 45) return Tick(1000);
        SetFit(true);  // as used: only the video is shown
        if (g.testVrCapture) {  // the VR side's cost in Float: the window capture, without SteamVR
          std::wstring err;
          if (!VrCaptureTestStart(&err)) vrError = err.empty() ? L"not built with FLOAT_VR" : err;
          VrTestAway(g.testVrAway);
        }
        phase = 5;
        Tick(10000);
      });
      return;
    case 5:
      if (samples.empty()) {
        VideoEval(kMarkJs, [](const std::wstring&) {});
        Cdp(L"Performance.enable", L"{}", [](const std::wstring&) {
          Cdp(L"Performance.getMetrics", L"{}", [](const std::wstring& r) { metricsStart = r; });
        });
        if (g.testProfile)
          Cdp(L"Profiler.enable", L"{}", [](const std::wstring&) {
            Cdp(L"Profiler.start", L"{}", [](const std::wstring&) {});
          });
      }
      if (g.testPage && !g.testBackground && samples.size() % 3 == 0) HoverThumbnail((int)samples.size() / 3);
      fittedSamples += g.fitShown;
      lowMemorySamples += g.memLow;
      lowAt.push_back(g.memLow);
      samples.push_back(TakeSnapshot());
      times.push_back(GetTickCount64());
      if (Long()) {
        probes.emplace_back();
        size_t i = probes.size() - 1;
        VideoEval(kProbeJs, [i](const std::wstring& r) {
          if (i < probes.size() && r != L"null") probes[i] = r;
        });
        if (times.back() - times.front() < (ULONGLONG)g.testMinutes * 60000) return Tick(10000);
      } else if (samples.size() < 30) {
        return Tick(1000);
      }
      Cdp(L"Performance.getMetrics", L"{}", [](const std::wstring& r) {
        metricsEnd = r;
        if (!g.testProfile) return Done();
        Cdp(L"Profiler.stop", L"{}", [](const std::wstring& p) {
          WriteUtf8(g.selftestDir + L"\\profile.json", p);  // summarized by run.ps1
          Done();
        });
      });
      return;
  }
}

// What the page showed, then the final playback state.
void Done() {
  if (g.testPage) {
    Preview(L"memtest", [] { Eval(kPageJs, [](const std::wstring& r) { Finish(r); }); });
    return;
  }
  Preview(L"memtest", [] {
    VideoEval(kPlayJs, [](const std::wstring& r) {
      playing = r.find(L"\"playing\":true") != std::wstring::npos;
      size_t p = r.find(L"\"progress\":");
      long frames = p == std::wstring::npos ? 0 : wcstol(r.c_str() + p + 11, nullptr, 10);
      if (frames < kMinProgressFrames) playing = false;  // stalled while "playing"
      Finish(r);
    });
  });
}

void Start() {
  int b = FrameWidth();
  SetWindowPos(g.hwnd, HWND_TOPMOST, 100, 100, Scale(640) + 2 * b, Scale(360) + 2 * b,
               SWP_SHOWWINDOW);
  SetForegroundWindow(g.hwnd);
  SetTimer(g.hwnd, kWatchdogTimer, 150000 + std::max(0, std::min(g.testMinutes, 600)) * 60000, nullptr);
  WatchFrames();
  if (g.testWithDiscord) {  // #13: the Discord window too, on this window's browser
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --discord --selftest-peer \"" + g.selftestDir + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (n && n < MAX_PATH && CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
      CloseHandle(pi.hThread);
      g_snapshotPeer = pi.hProcess;
    }
  }
  phase = 1;
  NavigateHome();  // as a normal start does
}

void OnNavigation() {
  if (phase == 1) {
    phase = 2;
    Tick(1500);
  } else if (phase == 3) {
    phase = 4;
    Tick(1000);
  }
}

}  // namespace mt

}  // namespace

// --discord --selftest <dir>: the Discord window (discord.h). First what needs
// no network (its profile, reduced motion, the message box, a link handed to
// the main window), then Discord itself: required only once its page loaded.
namespace dt {

const wchar_t kHandOffUrl[] = L"https://example.com/float-handoff";
const wchar_t kPopupUrl[] = L"https://example.com/float-popup";
bool g_loaded = false;  // discord.com loaded (CI may not reach it)
HANDLE g_peer = nullptr;  // the main window started beside this one (--selftest-peer)

// The main window too, on this window's data folder, while this one runs: it
// must get its WebView2 from the browser process this window started.
void StartPeer() {
  wchar_t exe[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (!n || n >= MAX_PATH) return;
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --selftest-peer \"" + g.selftestDir + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return;
  CloseHandle(pi.hThread);
  g_peer = pi.hProcess;
}

std::wstring PeerResult() {
  if (!g_peer) return L"not started";
  WaitForSingleObject(g_peer, 10000);  // started ~15 s ago: done by now
  std::wstring r = ReadUtf8(g.selftestDir + L"\\peer.json");
  DWORD code = STILL_ACTIVE;
  GetExitCodeProcess(g_peer, &code);
  if (code == STILL_ACTIVE) TerminateProcess(g_peer, 9);
  CloseHandle(g_peer);
  g_peer = nullptr;
  return r.empty() ? L"no peer.json (exit " + std::to_wstring(code) + L")" : r;
}

void Start() {
  int b = FrameWidth();
  SetWindowPos(g.hwnd, HWND_TOPMOST, 100, 100, Scale(720) + 2 * b, Scale(600) + 2 * b, SWP_SHOWWINDOW);
  SetForegroundWindow(g.hwnd);
  SetTimer(g.hwnd, kWatchdogTimer, 120000, nullptr);
  StartPeer();
  g.wv->Navigate(discord::kTestPage);  // on Discord's origin, served by Float (no network)
}

void Step() {
  switch (g_step) {
    case 1: {
      std::wstring profile;
      if (auto w13 = g.wv.As<ICoreWebView2_13>()) {
        ComPtr<ICoreWebView2Profile> p;
        CoStr name;
        if (SUCCEEDED(w13->get_Profile(p.Put())) && p && SUCCEEDED(p->get_ProfileName(name.Put())) && name.Get())
          profile = name.Get();
      }
      Record(L"discord_profile", profile == L"Discord", L"profile " + profile);
      // Discord's message box: an editable div (role textbox). Clicked, it is one line (Enter sends).
      Eval(L"(()=>{const d=document.createElement('div');d.contentEditable='true';d.setAttribute('role','textbox');"
           L"d.style.cssText='position:fixed;left:10px;top:10px;width:300px;height:60px;background:#333;color:#fff';"
           L"d.textContent='hi';document.body.appendChild(d);"
           L"return matchMedia('(prefers-reduced-motion: reduce)').matches+' '+Notification.permission})()",
           [](const std::wstring& r) {
             Record(L"discord_reduced_motion", r.find(L"true") == 1, L"prefers-reduced-motion: reduce matches: " + r);
             // D-2: allowed before Discord asks (no banner asking for them).
             Record(L"discord_notify_allowed", r.find(L"granted") != std::wstring::npos,
                    L"Notification.permission: " + r);
             Click(60, 40);
             Next(800);
           });
      return;
    }
    case 2: {
      Record(L"discord_chat_enter", g_editMsg.compare(0, 9, L"edit:1:hi") == 0, L"message " + g_editMsg);
      // A link to another site in a new window (as Discord opens one after "leave Discord?"): to the main window.
      std::wstring js = L"(()=>{const a=document.createElement('a');a.href='" + std::wstring(kPopupUrl) +
                        L"';a.target='_blank';a.textContent='link';a.style.cssText='position:fixed;left:10px;"
                        L"top:100px;width:200px;height:40px;display:block;background:#fff';"
                        L"document.body.appendChild(a);return 1})()";
      Eval(js.c_str(), [](const std::wstring&) {
        Click(40, 120);
        Next(1500);
      });
      return;
    }
    case 3:
      Record(L"discord_link_handoff", g.testHandOff == kPopupUrl, L"handed off " + g.testHandOff);
      g.testHandOff.clear();
      g.wv->Navigate(kHandOffUrl);  // a page that is not Discord: to the main window, not here
      Next(1500);
      return;
    case 4:
      Record(L"discord_handoff", g.testHandOff == kHandOffUrl && g.url.find(L"example.com") == std::wstring::npos,
             L"handed off " + g.testHandOff + L" | here " + g.url);
      // D-2: a notification as Discord shows one (a DM): to Float (NotificationReceived).
      Eval(L"(()=>{new Notification('Float test (#general)',{body:'hello\\nworld'});return 1})()",
           [](const std::wstring&) { Next(1500); });
      return;
    case 5: {
      Record(L"discord_notification", g_notifyMsg == L"notify:Float test (#general)|hello\nworld",
             L"received " + g_notifyMsg);
      // Its picture in VR (x64 builds), seen in the log.
      int w = 0, h = 0;
      std::vector<uint8_t> px = VrTestToast(L"たろう (#雑談, Float)", L"今夜いっしょにワールド行く？ 21時に集合で\nよろしく",
                                            L"手首を見ると開きます", &w, &h);
      Record(L"discord_vr_toast", SavePicture(L"discord-toast", px, w, h),
             L"picture " + std::to_wstring(w) + L"x" + std::to_wstring(h), false);
      g.wv->Navigate(discord::kHome);  // Discord: its login (CI is not logged in)
      Next(9000);
      return;
    }
    case 6: {
      // G-0: Windows' GPU counters, opened here and read at the next step (2 s).
      vrbench::GpuUse prime;
      if (GpuStatsOpen()) GpuStatsSample(FloatProcesses(), &prime);
      Eval(L"(()=>{window.__sci=null;fetch('/api/v9/science',{method:'POST',headers:{'Content-Type':'application/json'},"
           L"body:'{\"events\":[]}'}).then(r=>window.__sci=r.status,e=>window.__sci=String(e));"
           L"return {href:location.href,title:document.title,app:!!document.getElementById('app-mount')}})()",
           [](const std::wstring& r) {
             size_t h = r.find(L"\"href\":\"");
             std::wstring href = h == std::wstring::npos ? L"" : r.substr(h + 8, r.find(L'"', h + 8) - h - 8);
             g_loaded = discord::IsDiscordPage(href) && r.find(L"\"app\":true") != std::wstring::npos;
             ScreenShot(L"discord-login", nullptr);
             Record(L"discord_page", g_loaded, r, false);
             Next(2000);
           });
      return;
    }
    case 7: {
      // G-0: the GPU use of Float's processes, as the VR measurement reads it (seen in the log).
      std::vector<DWORD> pids = FloatProcesses();
      vrbench::GpuUse u;
      bool read = GpuStatsSample(pids, &u);
      GpuStatsClose();
      wchar_t gpu[256];
      std::swprintf(gpu, 256, L"%u processes, 3D %.1f%%, copy %.1f%%, video decode %.1f%%, other %.1f%%, VRAM %.1f MB, shared %.1f MB",
                    (unsigned)pids.size(), u.engine3d, u.copy, u.videoDecode, u.other, u.dedicatedMB, u.sharedMB);
      Record(L"gpu_counters", read && pids.size() > 1, std::wstring(read ? L"" : L"not read: ") + gpu, false);
      // #13 P0: both windows' processes (the main window's runs beside this one), the
      // shared browser's once, every one read.
      std::vector<vrbench::Proc> set = FloatProcessSet(true);
      vrbench::Total t = vrbench::TotalOf(set);
      bool twice = false;
      for (size_t i = 0; i < set.size(); ++i)
        for (size_t j = i + 1; j < set.size(); ++j) twice = twice || set[i].pid == set[j].pid;
      std::wstring kinds;
      for (int k = 0; k < vrbench::kKinds; ++k)
        if (t.kinds[k]) kinds += L" " + vrbench::KindNameW(k) + L"=" + std::to_wstring(t.kinds[k]);
      wchar_t sum[160];
      std::swprintf(sum, 160, L"%d processes, %d unread, WS %.1f MB, private WS %.1f MB, commit %.1f MB |", t.processes,
                    t.unread, t.ws / 1048576.0, t.privateWs / 1048576.0, t.commit / 1048576.0);
      Record(L"processes_both_windows",
             !twice && t.unread == 0 && t.kinds[vrbench::kHostDiscord] == 1 && t.kinds[vrbench::kHostMain] == 1 &&
                 t.kinds[vrbench::kBrowser] == 1 && t.kinds[vrbench::kRenderer] >= 2,
             std::wstring(sum) + kinds + (twice ? L" | a PID twice" : L""));
      // #13 P1: trimming spares the processes the other window uses while its memory target
      // is not LOW (its mark set here as if it were, then taken off: as if in use).
      if (HWND main = FindWindowW(kMainClass, nullptr)) {
        bool marked = SetPropW(main, kMemoryLowProp, reinterpret_cast<HANDLE>(1)) != FALSE;
        int all = TrimProcessTree();
        bool unmarked = RemovePropW(main, kMemoryLowProp) != nullptr;
        int mine = TrimProcessTree();
        Record(L"trim_other_window", marked && unmarked && all >= 4 && mine == 1,
               L"the video window LOW: " + std::to_wstring(all) + L" processes trimmed" +
                   (marked ? L"" : L" (its mark not set)") + L" | in use: " + std::to_wstring(mine) +
                   (unmarked ? L"" : L" (its mark not taken off)") + L" | " + std::to_wstring(t.processes) +
                   L" processes in all");
      }
      if (HWND main = FindWindowW(kMainClass, nullptr)) PostMessageW(main, WM_CLOSE, 0, 0);  // the peer: done
      // Discord's analytics: answered by Float (204), not by Discord (401 or 400 without a login).
      Eval(L"String(window.__sci)", [](const std::wstring& r) {
        Record(L"discord_telemetry_blocked", r == L"\"204\"", L"science POST status " + r, g_loaded);
        // The main window (VR on) opened beside this one (VR off), on the same browser process.
        std::wstring peer = PeerResult();
        Record(L"discord_shared_browser", peer.find(L"\"webview\": \"ok\"") != std::wstring::npos,
               peer + L" | here " + BrowserArguments());
        Finish();
      });
      return;
    }
  }
}

}  // namespace dt

std::wstring g_configIni, g_configData;  // where ConfigInit put the settings and data (before the test's own)

void SelfTestConfig() {
  CreateDirectoryW(g.selftestDir.c_str(), nullptr);
  g_configIni = g.iniPath;
  g_configData = g.dataDir;
  g.iniPath = g.selftestDir + L"\\Float.ini";
  g.dataDir = g.selftestDir + L"\\WebView2";
  auto sites = g.cfg.sites;
  g.cfg = Config();  // defaults, whatever the machine's Float.ini says
  g.cfg.sites = sites;
  g.cfg.restoreLastUrl = false;
  // The peer: VR on when last closed, the Discord window not (their VR settings
  // differ, as when the user has only one of them in VR).
  if (g.selftestPeer) g.cfg.vrOverlay = true;
  if (kVrEdition) {  // FloatVR: as ConfigInit sets them
    g.cfg.vrOverlay = true;
    g.cfg.topmost = false;
    g.cfg.fullscreenToMonitor = false;
  }
  if (g.memtest) {
    if (!g.testProductDefaults) {
      g.cfg.memorySaver = g.testSaver;
      g.cfg.hwDecodeOnly = g.testHw;
      g.cfg.strictTracking = g.testStrict;
      g.cfg.bufferAhead = 0;
      g.cfg.mediaBufferMb = 0;
      g.cfg.trimInFit = g.testMemLow;
      g.cfg.throttleInFit = false;
      g.cfg.youtubePlayer = false;
      g.cfg.youtubeHome = false;
      g.cfg.youtubeClean = false;
      g.cfg.blockAds = false;
      g.cfg.trimInBackground = false;
      g.cfg.trimAfterLoad = false;
      g.cfg.maxVideoHeight = 0;
    }
    if (g.testAhead >= 0) g.cfg.bufferAhead = std::min(g.testAhead, 3600);
    if (g.testThrottle >= 0) g.cfg.throttleInFit = g.testThrottle != 0;
    if (g.testYouTubePlayer >= 0) g.cfg.youtubePlayer = g.testYouTubePlayer != 0;
    if (g.testBrowse >= 0) g.cfg.youtubeClean = g.cfg.blockAds = g.testBrowse != 0;
    if (g.testYouTubeHome >= 0) g.cfg.youtubeHome = g.testYouTubeHome != 0;
    if (g.testMaxHeight >= 0) g.cfg.maxVideoHeight = std::min(g.testMaxHeight, 4320);
    if (g.testHwDecode >= 0) g.cfg.hwDecodeOnly = g.testHwDecode != 0;
    if (g.testMediaBuffer >= 0) g.cfg.mediaBufferMb = std::min(g.testMediaBuffer, 1024);
    if (g.testTrim >= 0) g.cfg.trimInFit = g.cfg.trimInBackground = g.cfg.trimAfterLoad = g.testTrim != 0;
    g.cfg.browserArgs = g.testArgs;
  }
}

// --selftest-peer: the main window beside the Discord window's self-test. It
// started (its WebView2 is there): says so in peer.json, then closes.
namespace peer {

void Report(const std::wstring& webview) {
  WriteUtf8(g.selftestDir + L"\\peer.json",
            L"{\"webview\": " + JsonStr(webview) + L", \"args\": " + JsonStr(BrowserArguments()) + L"}\n");
}

// It stays (its processes are counted beside the other window's) until that
// window closes it or is gone (looked for every 5 s, SelfTestTimer).
// --memtest --with-discord starts the Discord window this way: Discord's
// origin, as served by Float (no network, no login).
void Start() {
  Report(L"ok");
  g_selftestExit = 0;
  SetTimer(g.hwnd, kWatchdogTimer, 5000, nullptr);
  if (g.discord) g.wv->Navigate(discord::kTestPage);
  else g.wv->NavigateToString(L"<!doctype html><meta charset=utf-8><title>peer</title><body>peer");  // its renderer
}

}  // namespace peer

// FloatVR.exe --selftest <dir> (G-1): its own settings and data, in VR from the
// start (CI has no SteamVR: waiting), none of the PiP window's features, and
// while shown in VR (the capture alone here) the window off the screens and out
// of the taskbar, the capture still getting the page; the tray's "on the desktop
// too" and back.
namespace vt {

RECT g_start{};          // where the test put the window
std::wstring g_before;   // the capture before the page turned green (then: before it changed every frame)
ULONGLONG g_rateAt = 0;  // when the page started changing every frame
// #13 P1: the page resting out of sight
double g_restT0 = -1;          // the video's time before (vstats), ...
ULONGLONG g_restT0At = 0;      // ... read then
unsigned g_restArrived = 0, g_restCopied = 0;  // the capture's frames once it rested
std::wstring g_restDetail;
bool g_restOk = false;
double g_cssW = 0, g_ratio = 0;  // the page's CSS width and devicePixelRatio before G-2's half
long g_texW = 0;                 // the capture's width then

// "[a,b]" (ExecuteScript's JSON) -> a, b.
void TwoNumbers(const std::wstring& r, double* a, double* b) {
  const wchar_t* p = r.c_str() + (r.empty() ? 0 : 1);
  wchar_t* end = nullptr;
  *a = wcstod(p, &end);
  *b = end && *end == L',' ? wcstod(end + 1, nullptr) : 0;
}

long TextureWidth(const std::wstring& r) {
  size_t i = r.find(L"\"texture\":[");
  return i == std::wstring::npos ? -1L : wcstol(r.c_str() + i + 11, nullptr, 10);
}

bool EndsWith(const std::wstring& s, const wchar_t* tail) {
  size_t n = wcslen(tail);
  return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, tail) == 0;
}

void MenuIds(HMENU m, std::vector<UINT>* out) {
  for (int i = 0, n = GetMenuItemCount(m); i < n; ++i) {
    if (HMENU sub = GetSubMenu(m, i)) MenuIds(sub, out);
    else out->push_back(GetMenuItemID(m, i));
  }
}

bool OnScreen() {
  RECT r{};
  GetWindowRect(g.hwnd, &r);
  return MonitorFromRect(&r, MONITOR_DEFAULTTONULL) != nullptr;
}

bool ToolWindow() { return (GetWindowLongPtrW(g.hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0; }
bool Owned() { return GetWindow(g.hwnd, GW_OWNER) != nullptr; }

// The page changing every frame (or not).
void Animate(bool on, std::function<void()> then) {
  Eval(on ? L"(()=>{window.__stop=0;let n=0;const f=()=>{document.body.style.background=n++%2?'#00c800':'#00c400';"
            L"if(!window.__stop)requestAnimationFrame(f)};requestAnimationFrame(f);return 1})()"
          : L"(()=>{window.__stop=1;return 1})()",
       [then](const std::wstring&) { then(); });
}

std::wstring Where() {
  RECT r{};
  GetWindowRect(g.hwnd, &r);
  return L"at " + std::to_wstring(r.left) + L"," + std::to_wstring(r.top) + (OnScreen() ? L" on a screen" : L" off the screens") +
         (WindowOffTaskbar() ? L", out of the taskbar" : L"") + (Owned() ? L", owned (out of Alt+Tab)" : L"") +
         (ToolWindow() ? L", tool window" : L"") +
         (WindowParked() ? L", parked" : L"");
}

// The video's time in a "vstats:t,..." message (float.js), or -1.
double VideoTime(const std::wstring& m) {
  if (m.compare(0, 7, L"vstats:") != 0) return -1;
  return wcstod(m.c_str() + 7, nullptr);
}

long Frames(const std::wstring& r) {
  size_t i = r.find(L"\"frames\":");
  return i == std::wstring::npos ? -1L : (long)wcstoul(r.c_str() + i + 9, nullptr, 10);
}

void Start() {
  SetWindowPos(g.hwnd, nullptr, 100, 100, Scale(640), Scale(360), SWP_NOZORDER | SWP_SHOWWINDOW);
  GetWindowRect(g.hwnd, &g_start);
  SetTimer(g.hwnd, kWatchdogTimer, 120000, nullptr);
  VrWait();  // as at FloatVR's start (StartNavigation posts it): CI has no SteamVR, so it waits
  g.wv->NavigateToString(L"<!doctype html><meta charset=utf-8><body style='margin:0;background:#2040c0'>FloatVR</body>");
}

void Step() {
  switch (g_step) {  // Next counted it
    case 1: {
      Record(L"vr_edition_paths", EndsWith(g_configIni, L"\\FloatVR.ini") && !EndsWith(g_configData, L"\\Float\\WebView2"),
             L"settings " + g_configIni + L" | data " + g_configData);
      wchar_t title[256] = L"";
      GetWindowTextW(g.hwnd, title, 256);
      // The local runtime can connect before this step; CI takes the waiting path.
      const bool connected = VrActive();
      const bool startup = connected
          ? WindowParked() && !OnScreen() && WindowOffTaskbar() && Owned() && IsWindowVisible(g.hwnd)
          : !WindowParked() && OnScreen() && wcsstr(title, L"SteamVR の起動待ち");
      Record(L"vr_edition_waiting", VrWanted() && startup,
             std::wstring(connected ? L"connected | title " : L"waiting | title ") + title + L" | " + Where());
      Record(L"vr_edition_tray", WindowTrayIcon(), WindowTrayIcon() ? L"added" : L"Shell_NotifyIcon failed", false);
      // The menu (the tray's too): no PiP window's items.
      std::vector<UINT> ids;
      HMENU m = BuildMenu();
      MenuIds(m, &ids);
      DestroyMenu(m);
      auto has = [&ids](UINT id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
      std::wstring pip;
      static const UINT kPip[] = {IDM_TOPMOST, IDM_CLICKTHROUGH, IDM_FULLSCREEN, IDM_FS_MONITOR, IDM_ASPECT,
                                  IDM_VR_TOGGLE, IDM_OPACITY_0, IDM_CORNER_0, IDM_SIZE_0};
      for (UINT id : kPip)
        if (has(id)) pip += std::to_wstring(id) + L" ";
      Record(L"vr_edition_menu", pip.empty() && has(IDM_FIT) && has(IDM_SETTINGS) && has(IDM_EXIT),
             std::to_wstring(ids.size()) + L" items" + (pip.empty() ? L"" : L", PiP ones: " + pip));
      // Asked anyway (float.js, the keys): nothing happens.
      OnCommand(IDM_TOPMOST);
      OnCommand(IDM_OPACITY_0 + 5);
      OnCommand(IDM_CLICKTHROUGH);
      LONG_PTR ex = GetWindowLongPtrW(g.hwnd, GWL_EXSTYLE);
      Record(L"vr_edition_no_pip", !(ex & (WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT)) && !g.clickThrough,
             L"exstyle " + std::to_wstring((unsigned long long)ex));
      // Shown in VR (the capture alone: CI has no SteamVR): off the screens.
      std::wstring err;
      if (!VrCaptureTestStart(&err)) {
        Record(L"vr_edition_parked", false, L"capture: " + err);
        Finish();
        return;
      }
      Next(1500);
      return;
    }
    case 2: {
      g_before = VrCaptureTestResult();
      // G-3: in VR, Chromium's GPU process and FloatVR itself below normal in the GPU's scheduler.
      DWORD gpu = BrowserGpuProcess();
      long readError = 0, setError = 0;
      int theirs = GpuPriority(gpu, &readError), ours = GpuPriority(GetCurrentProcessId());
      auto hex = [](long e) {
        wchar_t b[16];
        wsprintfW(b, L"0x%08lX", (unsigned long)e);
        return std::wstring(b);
      };
      // Windows lets the class of another process be set, not read (STATUS_ACCESS_DENIED): set
      // again then, as FloatVR did. FloatVR's own can be read.
      std::wstring why;
      bool set = theirs == kGpuBelowNormal;
      if (theirs < 0) {
        set = GpuSetPriority(gpu, kGpuBelowNormal, &setError);
        why = L" (read: error " + hex(readError) + L", set: " + (set ? L"ok" : L"error " + hex(setError)) + L")";
      }
      Record(L"vr_edition_gpu_yield", set && VrGpuYielded() && ours == kGpuBelowNormal,
             L"GPU process " + std::to_wstring(gpu) + L": class " + std::to_wstring(theirs) + why +
                 (VrGpuYielded() ? L", lowered by FloatVR" : L", not lowered by FloatVR") + L" | FloatVR: class " +
                 std::to_wstring(ours) + L" (1 below normal, 2 normal)");
      Eval(L"(()=>{document.body.style.background='#00c800';return 1})()", [](const std::wstring&) { Next(1500); });
      return;
    }
    case 3: {
      std::wstring after = VrCaptureTestResult();
      bool green = after.find(L"\"center\":\"ff00c800\"") != std::wstring::npos;
      Record(L"vr_edition_parked", WindowParked() && !OnScreen() && WindowOffTaskbar() && Owned() && IsWindowVisible(g.hwnd) &&
                                       Frames(after) > Frames(g_before) && green,
             Where() + L" | before " + g_before + L" | green " + after);
      // G-2: VR asks for half of the page's pixels (CI has no headset to work it out from).
      g_texW = TextureWidth(after);
      Eval(L"[innerWidth,devicePixelRatio]", [](const std::wstring& r) {
        TwoNumbers(r, &g_cssW, &g_ratio);
        WindowSetPicture(0.5);
        Next(1500);
      });
      return;
    }
    case 4: {
      std::wstring after = VrCaptureTestResult();
      Eval(L"[innerWidth,devicePixelRatio]", [after](const std::wstring& r) {
        double css = 0, ratio = 0;
        TwoNumbers(r, &css, &ratio);
        RECT c = WebViewRect();
        long page = c.right - c.left, desk = WindowDeskPageWidth(), tex = TextureWidth(after);
        Record(L"vr_edition_picture",
               WindowPicture() == 0.5 && std::abs(page - desk / 2) <= 2 && std::fabs(css - g_cssW) <= 1 &&
                   std::fabs(ratio * 2 - g_ratio) < 0.02 && tex > 0 && tex < g_texW * 0.6,
               L"page " + std::to_wstring(page) + L" of " + std::to_wstring(desk) + L" px | CSS width " +
                   std::to_wstring((int)g_cssW) + L" -> " + std::to_wstring((int)css) + L" | devicePixelRatio " +
                   std::to_wstring(g_ratio).substr(0, 5) + L" -> " + std::to_wstring(ratio).substr(0, 5) +
                   L" | capture " + std::to_wstring(g_texW) + L" -> " + std::to_wstring(tex) + L" px wide");
        Next(10);
      });
      return;
    }
    case 5: {
      // G-4: a page that changes every frame; at most VrMaxFps pictures a second go to SteamVR.
      Animate(true, [] {
        g_before = VrCaptureTestResult();
        g_rateAt = GetTickCount64();
        Next(2000);
      });
      return;
    }
    case 6: {
      std::wstring after = VrCaptureTestResult();
      double s = (GetTickCount64() - g_rateAt) / 1000.0;
      double rate = (Frames(after) - Frames(g_before)) / s;
      Record(L"vr_edition_max_fps", rate >= 1 && rate <= g.cfg.vrMaxFps + 3,
             std::to_wstring((int)(rate + 0.5)) + L" pictures a second for SteamVR (VrMaxFps " +
                 std::to_wstring(g.cfg.vrMaxFps) + L"), over " + std::to_wstring(s).substr(0, 4) + L" s");
      // #13 P0: the VR load measurement, quicker, the page still changing every frame,
      // with a video playing in it (a canvas's stream: no network).
      Eval(L"(()=>{const c=document.createElement('canvas');c.width=320;c.height=180;const x=c.getContext('2d');"
           L"let n=0;setInterval(()=>{x.fillStyle=n++%2?'#c00':'#0c0';x.fillRect(0,0,320,180)},33);"
           L"const v=document.createElement('video');v.id='bv';v.muted=true;v.autoplay=true;"
           L"v.style.cssText='position:fixed;left:0;top:0;width:160px;height:90px';"
           L"v.srcObject=c.captureStream(30);document.body.appendChild(v);v.play().catch(()=>{});return 1})()",
           [](const std::wstring&) {
             std::wstring err;
             if (!VrTestBench(&err)) {
               Record(L"vr_bench_states", false, L"not started: " + err);
               g_step = 15;  // on to the desktop
               Animate(false, [] {
                 OnCommand(IDM_DESKTOP);
                 Next(800);
               });
               return;
             }
             Next(20000);
           });
      return;
    }
    case 7: {
      const vrbench::Phase* p = VrTestBenchPhases();
      std::wstring file = VrTestBenchFile();
      std::wstring json = file.empty() ? L"" : ReadUtf8(g.selftestDir + L"\\" + file);
      const wchar_t* names[] = {L"shown", L"away", L"hidden"};
      bool mem = true;
      std::wstring d = L"file " + (file.empty() ? std::wstring(L"none") : file);
      for (int k = 0; k < 3; ++k) {
        const vrbench::MemUse& m = p[k].mem;
        const vrbench::CaptureUse& c = p[k].capture;
        // All of FloatVR's processes, each read: the host, the browser, a renderer, ...
        mem = mem && m.Samples() >= 2 && !m.cpuPercent.empty() && m.unread == 0 &&
              m.kinds[vrbench::kHostMain] == 1 && m.kinds[vrbench::kBrowser] == 1 && m.kinds[vrbench::kRenderer] >= 1 &&
              vrbench::SpreadOf(m.wsMB).median > 1;
        wchar_t b[512];
        std::swprintf(b, 512,
                      L" | %ls: %d samples, %d processes (%d unread), WS %.1f MB, private WS %.1f MB, commit %.1f MB, "
                      L"CPU %.1f%%, %.0f faults/s; capture %.1f s: %.1f frames/s, %.1f copies/s, first picture",
                      names[k], m.Samples(), m.processes, m.unread, vrbench::SpreadOf(m.wsMB).median,
                      vrbench::SpreadOf(m.privateWsMB).median, vrbench::SpreadOf(m.commitMB).median,
                      vrbench::SpreadOf(m.cpuPercent).median, vrbench::SpreadOf(m.faultsPerSecond).median,
                      c.ms / 1000.0, c.PerSecond(c.arrived), c.PerSecond(c.copied));
        d += b;
        for (long ms : c.firstPictureMs) d += L" " + (ms < 0 ? std::wstring(L"none") : std::to_wstring(ms) + L" ms");
      }
      d += L" | kinds:";
      for (int k = 0; k < vrbench::kKinds; ++k)
        if (p[0].mem.kinds[k]) d += L" " + vrbench::KindNameW(k) + L"=" + std::to_wstring(p[0].mem.kinds[k]);
      // The page's video, read each second (float.js "vstats:").
      bool video = true;
      for (int k = 0; k < 3; ++k) {
        const vrbench::VideoUse& v = p[k].video;
        wchar_t b[160];
        std::swprintf(b, 160, L" | video %ls: %d readings, %.1f s, played %.2f s/s, %.1f frames/s, %dx%d", names[k],
                      v.reads, v.wallS, v.wallS > 0 ? v.playedS / v.wallS : 0.0, v.wallS > 0 ? v.frames / v.wallS : 0.0,
                      v.width, v.height);
        d += b;
      }
      video = p[0].video.reads >= 4 && p[0].video.wallS > 0 && p[0].video.width == 320 && p[0].video.height == 180 &&
              p[0].video.playedS > 0;
      // Shown: copies. Out of sight (V-4): the page is drawn, nothing copied. Hidden: seen in the log.
      bool capture = p[0].capture.copied > 0 && p[1].capture.arrived > 0 && p[1].capture.copied == 0;
      bool written = json.find(L"\"order\": [\"shown\", \"away\", \"hidden\"") != std::wstring::npos &&
                     json.find(L"\"memory\": {\"samples\"") != std::wstring::npos &&
                     json.find(L"\"frames\": 0, \"dropped\": null") != std::wstring::npos;  // no SteamVR: not zero
      bool videoJson = json.find(L"\"video\": {\"readings\"") != std::wstring::npos;
      Record(L"vr_bench_states", mem && capture && written && video && videoJson, d);
      // #13 P2: Windows 11 24H2 composes the capture's frames no more often than asked
      // (MinUpdateInterval): 3/4 of VrMaxFps's interval in sight, 4 a second out of it.
      // Elsewhere: as before. In sight, VrMaxFps pictures a second still go to VR
      // (the page here changes each frame, about 32 a second in CI).
      {
        std::wstring cap = VrTestCapture();
        bool can = cap.find(L"\"interval\": true") != std::wstring::npos;
        const vrbench::CaptureUse &shown = p[0].capture, &away = p[1].capture;
        double inSight = shown.PerSecond(shown.arrived), copies = shown.PerSecond(shown.copied),
               out = away.PerSecond(away.arrived), fps = g.cfg.vrMaxFps;
        wchar_t b[320];
        std::swprintf(b, 320, L"MinUpdateInterval %ls | shown: %.1f frames/s, %.1f copies/s (VrMaxFps %d) | "
                              L"away: %.1f frames/s | in the file: %ls",
                      can ? L"works" : L"not on this Windows", inSight, copies, g.cfg.vrMaxFps, out,
                      json.find(L"\"minUpdateInterval\": ") != std::wstring::npos ? L"yes" : L"NO");
        Record(L"vr_capture_interval",
               json.find(L"\"minUpdateInterval\": ") != std::wstring::npos &&
                   (!can || (inSight <= fps * 4 / 3 + 3 && copies >= fps * 0.75 && out > 0 && out <= 6)),
               b, can);
        double share = shown.DirtyShare();
        std::swprintf(b, 320, L"the frames' changed share: shown %.3f, away %.3f (-1: Windows did not say) | %ls",
                      share, away.DirtyShare(),
                      json.find(L"\"dirtyShare\": ") != std::wstring::npos ? L"in the file" : L"NOT in the file");
        Record(L"vr_capture_dirty", json.find(L"\"dirtyShare\": ") != std::wstring::npos, b, false);
      }
      // The video in a child frame (as YouTube's player is): its numbers relayed up by float.js.
      g_vstatsMsg.clear();
      Eval(L"(()=>{document.getElementById('bv').remove();const f=document.createElement('iframe');"
           L"f.style.cssText='position:fixed;left:0;top:0;width:200px;height:120px;border:0';"
           L"f.srcdoc='<body style=margin:0><canvas id=c width=64 height=36></canvas><video id=v muted autoplay></video>"
           L"<script>const c=document.getElementById(\"c\"),x=c.getContext(\"2d\");let n=0;"
           L"setInterval(()=>{x.fillStyle=n++%2?\"#00c\":\"#0cc\";x.fillRect(0,0,64,36)},33);"
           L"const v=document.getElementById(\"v\");v.srcObject=c.captureStream(30);v.play().catch(()=>{})</script>';"
           L"document.body.appendChild(f);return 1})()",
           [](const std::wstring&) { Next(2000); });
      return;
    }
    case 8:
      RunScript(L"window.__float&&__float.stats()");
      Next(800);
      return;
    case 9: {
      Record(L"vr_bench_video_frame", g_vstatsMsg.find(L",64,36,") != std::wstring::npos,
             g_vstatsMsg.empty() ? L"no vstats from the frame" : g_vstatsMsg, false);
      // #13 P1: out of sight for 2 s and not in use (VrRestAway), the page rests: not
      // drawn, so no frames come though it changes every frame; its video goes on.
      g_restT0 = VideoTime(g_vstatsMsg);
      g_restT0At = GetTickCount64();
      VrTestAway(true);
      Next(3000);
      return;
    }
    case 10:
      g_restOk = VrPageResting();
      g_restDetail = g_restOk ? L"resting 3 s after going out of sight" : L"not resting 3 s after going out of sight";
      VrTestCounts(&g_restArrived, &g_restCopied);
      g_vstatsMsg.clear();
      RunScript(L"window.__float&&__float.stats()");
      Next(1500);
      return;
    case 11: {
      unsigned a = 0, c = 0;
      VrTestCounts(&a, &c);
      bool still = VrPageResting() && a - g_restArrived <= 1 && c == g_restCopied;
      g_restDetail += L" | resting 1.5 s: " + std::to_wstring(a - g_restArrived) + L" frames came, " +
                      std::to_wstring(c - g_restCopied) + L" copied";
      double t1 = VideoTime(g_vstatsMsg), wall = (GetTickCount64() - g_restT0At) / 1000.0;
      wchar_t b[160];
      std::swprintf(b, 160, L"the video (a child frame's) from %.2f s to %.2f s in %.1f s, the last %.1f s of it resting",
                    g_restT0, t1, wall, wall - 2.0);
      Record(L"vr_rest_video", g_restT0 >= 0 && t1 >= 0 && t1 - g_restT0 >= wall * 0.5, b, false);
      // In sight again: drawn at once, but before its new picture the trigger does not click the old one.
      VrTestAway(false);
      RECT r = WebViewRect();
      float x = (r.right - r.left) / 2.0f, y = (r.bottom - r.top) / 2.0f;
      bool dropped = !VrTestPointer(301 /*VREvent_MouseButtonDown*/, x, y, 0);
      VrTestPointer(302 /*VREvent_MouseButtonUp*/, x, y, 0);
      g_restDetail += dropped ? L" | the trigger on the old picture: dropped" : L" | the trigger on the old picture: CLICKED";
      g_restOk = g_restOk && still && dropped;
      VrTestCounts(&g_restArrived, &g_restCopied);
      Next(1200);
      return;
    }
    case 12: {
      unsigned a = 0, c = 0;
      VrTestCounts(&a, &c);
      DWORD px = 0;
      bool drawn = false;
      long ms = VrTestWoke(&px, &drawn);
      // Its first picture is the page (green, changing), not the empty window captured while it rested.
      bool page = px == 0xff00c800 || px == 0xff00c400;
      RECT r = WebViewRect();
      float x = (r.right - r.left) / 2.0f, y = (r.bottom - r.top) / 2.0f;
      bool click = VrTestPointer(301, x, y, 0) && VrTestPointer(302, x, y, 0);
      wchar_t b[200];
      std::swprintf(b, 200, L" | awake: %u frames came, %u copied in 1.2 s; the first copied %ld ms after waking (%ls), "
                            L"its middle %08lx; the trigger then: %ls",
                    a - g_restArrived, c - g_restCopied, ms, drawn ? L"after float.js said drawn" : L"after 1 s",
                    (unsigned long)px, click ? L"clicked" : L"DROPPED");
      g_restDetail += b;
      Record(L"vr_rest_away", g_restOk && !VrPageResting() && c > g_restCopied && ms >= 0 && page && click, g_restDetail);
      // #13 P1: used in VR (the trigger held), as if active: TrimInBackground's LOW ends.
      g.background = true;
      UpdateMemoryTarget();
      g_restOk = g.memLow;
      VrTestPointer(301, x, y, 0);
      Next(400);
      return;
    }
    case 13: {
      bool fore = !g.background && !g.memLow;
      Record(L"vr_use_foreground", g_restOk && fore,
             std::wstring(L"background, LOW: ") + (g_restOk ? L"yes" : L"NO") + L" | the trigger held 0.4 s: " +
                 (fore ? L"foreground, NORMAL" : g.background ? L"still background" : L"memory target still LOW"));
      RECT r = WebViewRect();
      VrTestPointer(302, (r.right - r.left) / 2.0f, (r.bottom - r.top) / 2.0f, 0);
      // #13 P2: resting long (here 0.3 s, else a minute), the capture's frame pool goes too;
      // back in sight it is made again, and its first picture is still the page.
      VrTestRestRelease(300);
      VrTestAway(true);
      Next(3200);
      return;
    }
    case 14: {
      g_restDetail = L"resting " + std::wstring(VrPageResting() ? L"yes" : L"NO") + L", capture " + VrTestCapture();
      g_restOk = VrPageResting() && VrTestCapture().find(L"\"paused\": true") != std::wstring::npos;
      VrTestCounts(&g_restArrived, &g_restCopied);
      VrTestAway(false);
      Next(1200);
      return;
    }
    case 15: {
      unsigned a = 0, c = 0;
      VrTestCounts(&a, &c);
      DWORD px = 0;
      bool drawn = false;
      long ms = VrTestWoke(&px, &drawn);
      bool page = px == 0xff00c800 || px == 0xff00c400;
      std::wstring cap = VrTestCapture();
      wchar_t b[200];
      std::swprintf(b, 200, L" | awake: capture %ls, %u frames came, %u copied in 1.2 s; the first %ld ms after waking, "
                            L"its middle %08lx",
                    cap.c_str(), a - g_restArrived, c - g_restCopied, ms, (unsigned long)px);
      Record(L"vr_rest_release",
             g_restOk && cap.find(L"\"paused\": false") != std::wstring::npos && c > g_restCopied && ms >= 0 && page,
             g_restDetail + b);
      VrTestRestRelease(0);
      Animate(false, [] {
        OnCommand(IDM_DESKTOP);  // the tray: on the desktop too
        Next(800);
      });
      return;
    }
    case 16: {
      // On the desktop: where it was, all of its pixels (G-2).
      auto same = [](const RECT& r) {
        return r.left == g_start.left && r.top == g_start.top && r.right == g_start.right && r.bottom == g_start.bottom;
      };
      RECT r{};
      GetWindowRect(g.hwnd, &r);
      bool desk = !WindowParked() && OnScreen() && !WindowOffTaskbar() && !Owned() && same(r) && WindowPicture() == 1.0;
      std::wstring there = Where();
      OnCommand(IDM_DESKTOP);  // and off the screens again, at half of the pixels again
      bool again = WindowParked() && !OnScreen() && WindowOffTaskbar() && Owned() && WindowPicture() == 0.5;
      std::wstring away = Where();
      VrStop();  // out of VR: back on the desktop
      GetWindowRect(g.hwnd, &r);
      bool back = !WindowParked() && OnScreen() && !WindowOffTaskbar() && !Owned() && same(r) && WindowPicture() == 1.0;
      Record(L"vr_edition_desktop", desk && again && back,
             L"desktop " + there + L" | again " + away + L" | VR off " + Where());
      Finish();
      return;
    }
  }
}

}  // namespace vt

bool SelfTestInitFailed(HRESULT hr) {
  if (g.selftestDir.empty() || g.memtest) return false;
  wchar_t code[16];
  wsprintfW(code, L"0x%08X", (unsigned)hr);
  if (g.selftestPeer) {
    peer::Report(std::wstring(L"failed ") + code);
    g_selftestExit = 1;
    return true;
  }
  Record(L"webview_init", false, std::wstring(L"WebView2 did not start: ") + code);
  Finish();
  return true;
}

void SelfTestStart() {
  if (g.memtest) return mt::Start();
  if (g.selftestPeer) return peer::Start();
  if (g.discord) return dt::Start();
  if (kVrEdition) return vt::Start();
  int b = FrameWidth();
  SetWindowPos(g.hwnd, HWND_TOPMOST, 100, 100, Scale(640) + 2 * b, Scale(360) + 2 * b,
               SWP_SHOWWINDOW);
  SetForegroundWindow(g.hwnd);
  SetTimer(g.hwnd, kWatchdogTimer, 240000, nullptr);
  g.wv->NavigateToString(LoadTextResource(IDR_TEST_HTML).c_str());
}

// Give the search page one HTTP 404, then let the ordinary page handler answer
// the retry. This exercises recovery without depending on YouTube's response.
bool SelfTestLightHome404() {
  if (!g_failNextLightHome) return false;
  g_failNextLightHome = false;
  g_lightHome404 = true;
  return true;
}

void SelfTestOnNavigation() {
  if (g.selftestDir.empty()) return;
  if (g.memtest) return mt::OnNavigation();
  if (g.selftestPeer) return;  // it waits for the Discord window
  if (g_step == 0) Next(2500);
}

bool SelfTestMenuAsked() {
  ++g_menuAsks;
  return g_menuQuiet;
}

void SelfTestOnMessage(const std::wstring& msg) {
  if (msg.compare(0, 7, L"aspect:") == 0) g_aspectMsg = msg;
  if (msg.compare(0, 8, L"yt:watch") == 0) g_ytMsg = msg;
  if (msg.compare(0, 5, L"edit:") == 0) g_editMsg = msg;
  if (msg.compare(0, 7, L"notify:") == 0) g_notifyMsg = msg;
  if (msg.compare(0, 7, L"vstats:") == 0) g_vstatsMsg = msg;
}

void SelfTestTimer(UINT id) {
  if (g.selftestDir.empty() || (id != kStepTimer && id != kWatchdogTimer)) return;
  KillTimer(g.hwnd, id);
  if (g.selftestPeer) {  // it reported already: it stays while the window that started it does
    if (FindWindowW(g.discord ? kMainClass : kDiscordClass, nullptr)) SetTimer(g.hwnd, kWatchdogTimer, 5000, nullptr);
    else PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
    return;
  }
  if (g.memtest) {
    if (id == kWatchdogTimer) mt::Finish(L"\"watchdog at phase " + std::to_wstring(mt::phase) + L"\"");
    else mt::Step();
  } else if (id == kWatchdogTimer) {
    Record(L"watchdog", false, L"timed out at step " + std::to_wstring(g_step));
    Finish();
  } else if (g.discord) {
    dt::Step();
  } else if (kVrEdition) {
    vt::Step();
  } else {
    Step();
  }
}
