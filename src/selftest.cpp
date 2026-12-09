// --selftest <dir>: drives the real window + WebView2 through the main
// features and writes selftest.json plus screenshots. Built only with
// -DFLOAT_SELFTEST=ON (CI); release builds do not contain this file.
#include "app.h"

#include <psapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "resource.h"

int g_selftestExit = 1;

namespace {

const UINT kStepTimer = 42, kWatchdogTimer = 43;
int g_step = 0;
int g_failures = 0;
std::wstring g_results;
std::wstring g_aspectMsg;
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

bool Passed(const std::wstring& json) { return json.find(L"\"pass\":true") != std::wstring::npos; }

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

// WebView2's own rendering of the page into <dir>\<name>.png.
void Preview(const wchar_t* name) {
  std::wstring path = g.selftestDir + L"\\" + name + L".png";
  IStream* s = nullptr;
  if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL,
                                    TRUE, nullptr, &s)))
    return;
  g.wv->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, s,
                       Callback<ICoreWebView2CapturePreviewCompletedHandler>([s](HRESULT) -> HRESULT {
                         s->Release();
                         return S_OK;
                       }).Get());
}

struct Mem { SIZE_T ws = 0, priv = 0; };

Mem ProcessMem(HANDLE p) {
  PROCESS_MEMORY_COUNTERS_EX pmc{};
  pmc.cb = sizeof(pmc);
  Mem m;
  if (GetProcessMemoryInfo(p, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
    m.ws = pmc.WorkingSetSize;
    m.priv = pmc.PrivateUsage;
  }
  return m;
}

// Memory of Float itself and of all WebView2 processes it uses, while a
// video is playing. Informational (never fails the run).
void RecordMemory() {
  Mem host = ProcessMem(GetCurrentProcess());
  Mem wv;
  UINT count = 0;
  std::wstring kinds;
  if (auto e8 = g.env.As<ICoreWebView2Environment8>()) {
    ComPtr<ICoreWebView2ProcessInfoCollection> list;
    if (SUCCEEDED(e8->GetProcessInfos(list.Put())) && list) {
      list->get_Count(&count);
      for (UINT i = 0; i < count; ++i) {
        ComPtr<ICoreWebView2ProcessInfo> info;
        if (FAILED(list->GetValueAtIndex(i, info.Put())) || !info) continue;
        INT32 pid = 0;
        COREWEBVIEW2_PROCESS_KIND kind = COREWEBVIEW2_PROCESS_KIND_BROWSER;
        info->get_ProcessId(&pid);
        info->get_Kind(&kind);
        kinds += std::to_wstring((int)kind) + L" ";
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid)) {
          Mem m = ProcessMem(h);
          wv.ws += m.ws;
          wv.priv += m.priv;
          CloseHandle(h);
        }
      }
    }
  }
  auto mb = [](SIZE_T b) {
    wchar_t t[32];
    swprintf(t, 32, L"%.1f MB", b / 1048576.0);
    return std::wstring(t);
  };
  Record(L"memory_info", true,
         L"Float.exe: working set " + mb(host.ws) + L", private " + mb(host.priv) +
             L" | WebView2: " + std::to_wstring(count) + L" processes (kinds " + kinds +
             L"), working set " + mb(wv.ws) + L", private " + mb(wv.priv),
         false);
}

POINT WindowCenter() {
  RECT r;
  GetWindowRect(g.hwnd, &r);
  return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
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
  int n = WideCharToMultiByte(CP_UTF8, 0, json.c_str(), (int)json.size(), nullptr, 0, nullptr, nullptr);
  std::string u(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, json.c_str(), (int)json.size(), &u[0], n, nullptr, nullptr);
  std::wstring path = g.selftestDir + L"\\selftest.json";
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f != INVALID_HANDLE_VALUE) {
    DWORD w = 0;
    WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(f);
  }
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
    case 9: {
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
      Record(L"shortcut_map", KeyToCommand(VK_F11, false) == IDM_FIT &&
                                  KeyToCommand(VK_F5, false) == IDM_RELOAD &&
                                  KeyToCommand(VK_F11, true) == IDM_NONE,
             L"");
      NavigateHome();
      Next(1500);
      return;
    }
    case 10:
      Eval(L"(()=>{const n=document.querySelectorAll('nav a').length;"
           L"return {pass:n>=3&&!!document.getElementById('q'),links:n}})()",
           [](const std::wstring& r) {
             Record(L"home_page", Passed(r), r);
             ScreenShot(L"05-home", nullptr);
             Preview(L"05-home");
             Next(500);
           });
      return;
    case 11:
      Finish();
      return;
  }
}

}  // namespace

void SelfTestConfig() {
  CreateDirectoryW(g.selftestDir.c_str(), nullptr);
  g.iniPath = g.selftestDir + L"\\Float.ini";
  g.dataDir = g.selftestDir + L"\\WebView2";
  auto sites = g.cfg.sites;
  g.cfg = Config();  // defaults, whatever the machine's Float.ini says
  g.cfg.sites = sites;
  g.cfg.restoreLastUrl = false;
}

void SelfTestStart() {
  int b = FrameWidth();
  SetWindowPos(g.hwnd, HWND_TOPMOST, 100, 100, Scale(640) + 2 * b, Scale(360) + 2 * b,
               SWP_SHOWWINDOW);
  SetForegroundWindow(g.hwnd);
  SetTimer(g.hwnd, kWatchdogTimer, 120000, nullptr);
  g.wv->NavigateToString(LoadTextResource(IDR_TEST_HTML).c_str());
}

void SelfTestOnNavigation() {
  if (g_step == 0) Next(2500);
}

void SelfTestOnMessage(const std::wstring& msg) {
  if (msg.compare(0, 7, L"aspect:") == 0) g_aspectMsg = msg;
}

void SelfTestTimer(UINT id) {
  KillTimer(g.hwnd, id);
  if (id == kWatchdogTimer) {
    Record(L"watchdog", false, L"timed out at step " + std::to_wstring(g_step));
    Finish();
  } else {
    Step();
  }
}
