// The host window: borderless, resizable from a thin frame, optionally
// topmost / translucent / click-through, plus the menu, shortcuts and URL bar.
#include "app.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "discord.h"
#include "resource.h"

namespace {

const wchar_t* Class() { return g.discord ? kDiscordClass : kMainClass; }
const int kHotkeyId = 1;
const int kMinW = 160, kMinH = 90;  // minimum video area (DIPs)
const int kEdgeGap = 16;           // the window's gap from the screen's edges at start and in the corners (DIPs)

// Not in older SDK headers.
const DWORD kDwmUseDarkMode = 20;       // DWMWA_USE_IMMERSIVE_DARK_MODE
const DWORD kDwmCornerPreference = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
const DWORD kDwmBorderColor = 34;       // DWMWA_BORDER_COLOR
const DWORD kCornerDefault = 0, kCornerNone = 1, kCornerSmall = 3;

WNDPROC g_editProc = nullptr;
HBRUSH g_barBrush = nullptr;
bool g_active = false;
int g_vrUse = -1;  // #13 P1: Float in use in VR (WindowVrUse): 1 yes, 0 no, -1 not in VR
std::wstring g_pageTitle;

const COLORREF kBarColor = RGB(30, 30, 30);

// FloatVR (G-1): while shown in VR the window is off the screens (parked) and
// out of the taskbar and Alt+Tab; the tray icon reaches it.
bool g_parked = false;
bool g_onDesk = false;    // the tray's "on the desktop too" while in VR
bool g_closing = false;   // VR stopped by the window's end: left where it is
POINT g_deskAt{};         // where it was on the desktop
bool g_tray = false;      // the tray icon is there
bool g_offTaskbar = false;  // its taskbar button taken away
// G-2: off the screens, the page is drawn at this share of its pixels on the
// desktop (what VR can show), its layout as on the desktop.
double g_picture = 1.0;      // now (1 on the desktop)
double g_wantPicture = 1.0;  // asked by VR
SIZE g_deskPage{};           // the page's size on the desktop (physical pixels) while at a share
UINT g_taskbarCreated = 0;  // Explorer restarted: the tray icon again
const UINT kTrayId = 1;

// The PiP features (not in FloatVR): from the menu, keys, float.js or the system menu.
bool PipOnly(UINT id) {
  switch (id) {
    case IDM_TOPMOST: case IDM_CLICKTHROUGH: case IDM_FULLSCREEN: case IDM_FS_MONITOR: case IDM_ASPECT:
    case IDM_OPACITY_UP: case IDM_OPACITY_DOWN: case IDM_GROW: case IDM_SHRINK: case IDM_VR_TOGGLE:
      return true;
  }
  return (id >= IDM_OPACITY_0 && id < IDM_OPACITY_0 + 8) || (id >= IDM_CORNER_0 && id < IDM_CORNER_0 + 4) ||
         (id >= IDM_SIZE_0 && id < IDM_SIZE_0 + 4);
}

int UrlBarHeight() { return g.urlBar ? Scale(32) : 0; }

RECT WorkArea() {
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
  return mi.rcWork;
}

RECT ContentRect() {
  RECT rc;
  GetClientRect(g.hwnd, &rc);
  int b = FrameWidth();
  rc.left += b;
  rc.top += b + UrlBarHeight();
  rc.right -= b;
  rc.bottom -= b;
  if (rc.right < rc.left) rc.right = rc.left;
  if (rc.bottom < rc.top) rc.bottom = rc.top;
  return rc;
}

void SetCorners(DWORD pref) {
  DwmSetWindowAttribute(g.hwnd, kDwmCornerPreference, &pref, sizeof(pref));
}

void ApplyLayered() {
  if (kVrEdition) return;  // never translucent: Opacity is the VR overlay's alone
  LONG_PTR ex = GetWindowLongPtrW(g.hwnd, GWL_EXSTYLE);
  bool layered = g.cfg.opacity < 100 || g.clickThrough;
  LONG_PTR nex = ex & ~(LONG_PTR)(WS_EX_LAYERED | WS_EX_TRANSPARENT);
  if (layered) nex |= WS_EX_LAYERED;
  if (g.clickThrough) nex |= WS_EX_TRANSPARENT;
  if (nex != ex) SetWindowLongPtrW(g.hwnd, GWL_EXSTYLE, nex);
  if (layered) {
    SetLayeredWindowAttributes(g.hwnd, 0, (BYTE)MulDiv(g.cfg.opacity, 255, 100), LWA_ALPHA);
  }
}

// Resizes the window so that the video area becomes cw x ch, keeping the
// corner closest to the screen corner in place, and stays on screen.
// Which half of the work area the window is in, across and down: the window
// keeps the sides nearer the screen's edges when it changes size.
void ScreenHalf(const RECT& wr, const RECT& wa, bool* right, bool* bottom) {
  *right = (wr.left + wr.right) / 2 > (wa.left + wa.right) / 2;
  *bottom = (wr.top + wr.bottom) / 2 > (wa.top + wa.bottom) / 2;
}

void ApplyContentSize(int cw, int ch) {
  if (g.fullscreen || IsIconic(g.hwnd)) return;
  RECT wr;
  GetWindowRect(g.hwnd, &wr);
  RECT wa = WorkArea();
  int b = FrameWidth(), extraW = 2 * b, extraH = 2 * b + UrlBarHeight();
  int maxW = (wa.right - wa.left) - extraW, maxH = (wa.bottom - wa.top) - extraH;
  if (cw > maxW || ch > maxH) {
    double k = std::min((double)maxW / cw, (double)maxH / ch);
    cw = (int)std::lround(cw * k);
    ch = (int)std::lround(ch * k);
  }
  cw = std::max(cw, Scale(kMinW));
  ch = std::max(ch, Scale(kMinH) / 2);
  int W = cw + extraW, H = ch + extraH;
  if (g_parked) {  // FloatVR off the screens: only its size (what VR shows), at its share of the pixels (G-2)
    g_deskPage = SIZE{cw, ch};
    W = (int)std::lround(cw * g_picture) + extraW;
    H = (int)std::lround(ch * g_picture) + extraH;
    SetWindowPos(g.hwnd, nullptr, 0, 0, W, H, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return;
  }
  bool right, bottom;
  ScreenHalf(wr, wa, &right, &bottom);
  int x = right ? wr.right - W : wr.left;
  int y = bottom ? wr.bottom - H : wr.top;
  x = std::max<int>(wa.left, std::min<int>(x, wa.right - W));
  y = std::max<int>(wa.top, std::min<int>(y, wa.bottom - H));
  SetWindowPos(g.hwnd, nullptr, x, y, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
}

RECT DefaultRect() {
  RECT wa{};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  int b = Scale(g.cfg.frame), m = Scale(kEdgeGap);
  int W = Scale(480) + 2 * b, H = Scale(270) + 2 * b;
  RECT r{wa.right - m - W, wa.bottom - m - H, 0, 0};
  // Discord: its server and channel lists do not get narrower (~310 px between
  // them), so wide enough for the messages beside them; at the right, from the top.
  if (g.discord) {
    W = Scale(720) + 2 * b;
    H = std::min(Scale(600) + 2 * b, (int)(wa.bottom - wa.top) - 2 * m);
    r = RECT{wa.right - m - W, wa.top + m, 0, 0};
  }
  r.right = r.left + W;
  r.bottom = r.top + H;
  return r;
}

// ---- FloatVR (G-1): off the screens while in VR, the tray icon ----

// Right of all the screens (the virtual screen), at its top.
POINT ParkAt() {
  return POINT{GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + Scale(100),
               GetSystemMetrics(SM_YVIRTUALSCREEN)};
}

// Out of the taskbar and Alt+Tab, or back. The window stays shown and keeps
// its styles: made a tool window (WS_EX_TOOLWINDOW) as the capture started,
// hidden for that or not, Windows.Graphics.Capture got no frames of it (CI).
// Owned by another window (never shown), it is left out of Alt+Tab and the
// taskbar, and its frames keep coming; the taskbar is told as well.
void SetSwitchable(bool on) {
  static HWND owner = nullptr;  // never destroyed: an owner takes the windows it owns with it
  if (!on && !owner)
    owner = CreateWindowExW(0, L"STATIC", nullptr, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g.inst, nullptr);
  if (owner) SetWindowLongPtrW(g.hwnd, GWLP_HWNDPARENT, on ? 0 : (LONG_PTR)owner);
  ComPtr<ITaskbarList> bar;
  HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskbarList),
                                reinterpret_cast<void**>(bar.Put()));
  if (SUCCEEDED(hr)) hr = bar->HrInit();
  if (SUCCEEDED(hr)) hr = on ? bar->AddTab(g.hwnd) : bar->DeleteTab(g.hwnd);
  g_offTaskbar = !on && SUCCEEDED(hr);
}

// The page's size as on the desktop (physical pixels): kept while drawn at a
// share (not worked back from it: no pixel lost in the rounding).
SIZE DeskPage() {
  if (g_picture != 1.0) return g_deskPage;
  RECT c = ContentRect();
  return SIZE{c.right - c.left, c.bottom - c.top};
}

// G-2: the page drawn at the share of its pixels VR asks for while off the
// screens, at all of them on the desktop. Its CSS size stays: the window's
// pixels and WebView2's pixels per CSS pixel change together (the page sees
// devicePixelRatio change, not its width: video players pick a smaller video).
void ApplyPicture() {
  double k = g_parked ? g_wantPicture : 1.0;
  if (k == g_picture || !g.hwnd) return;
  SIZE page = DeskPage();
  g_deskPage = page;
  g_picture = k;  // before the move: WM_WINDOWPOSCHANGED keeps the desktop's size
  if (auto c3 = g.ctrl.As<ICoreWebView2Controller3>()) {
    c3->put_ShouldDetectMonitorScaleChanges(k == 1.0);
    c3->put_RasterizationScale(g.dpi / 96.0 * k);
  }
  int b = FrameWidth();
  SetWindowPos(g.hwnd, nullptr, 0, 0, (int)std::lround(page.cx * k) + 2 * b,
               (int)std::lround(page.cy * k) + 2 * b + UrlBarHeight(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Off the screens (the page drawn as before, for the capture), or back where it was.
void Park(bool off, bool activate) {
  if (off == g_parked) return;
  if (off) {
    if (IsIconic(g.hwnd)) ShowWindow(g.hwnd, SW_SHOWNOACTIVATE);  // minimized, the page draws nothing for VR
    RECT r;
    GetWindowRect(g.hwnd, &r);
    g_deskAt = POINT{r.left, r.top};
    g_parked = true;
    POINT p = ParkAt();
    SetWindowPos(g.hwnd, nullptr, p.x, p.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SetSwitchable(false);
    ApplyPicture();
    if (!IsWindowVisible(g.hwnd)) ShowWindow(g.hwnd, SW_SHOWNOACTIVATE);
    return;
  }
  SetSwitchable(true);
  g_parked = false;
  ApplyPicture();  // all of its pixels again
  RECT r;
  GetWindowRect(g.hwnd, &r);
  int W = r.right - r.left, H = r.bottom - r.top;
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromPoint(g_deskAt, MONITOR_DEFAULTTONEAREST), &mi);
  const RECT& wa = mi.rcWork;  // where it was, on its screen
  int x = std::max<int>(wa.left, std::min<int>(g_deskAt.x, wa.right - W));
  int y = std::max<int>(wa.top, std::min<int>(g_deskAt.y, wa.bottom - H));
  SetWindowPos(g.hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  if (!IsWindowVisible(g.hwnd)) ShowWindow(g.hwnd, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
  if (activate) SetForegroundWindow(g.hwnd);
}

void UpdatePark(bool activate = false) {
  if (!kVrEdition || !g.hwnd || g_closing) return;
  Park(VrActive() && !g_onDesk, activate);
}

std::wstring TrayTip() {
  std::wstring t = std::wstring(kAppName) + (g.discord ? L" Discord" : L"");
  if (VrActive()) return t + (g_parked ? L"：VR に表示中" : L"：VR と PC の画面に表示中");
  return t + (VrWanted() ? L"：SteamVR の起動待ち" : L"");
}

void TrayIcon(DWORD what) {
  if (!kVrEdition || !g.hwnd) return;
  static HICON icon = (HICON)LoadImageW(g.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                        GetSystemMetrics(SM_CYSMICON), 0);
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof(n);
  n.hWnd = g.hwnd;
  n.uID = kTrayId;
  if (what != NIM_DELETE) {
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = WM_APP_TRAY;
    n.hIcon = icon;
    lstrcpynW(n.szTip, TrayTip().c_str(), ARRAYSIZE(n.szTip));
  }
  if (what == NIM_MODIFY && !g_tray) return;
  BOOL ok = Shell_NotifyIconW(what, &n);
  if (what == NIM_ADD) {
    g_tray = ok != FALSE;
    n.uVersion = NOTIFYICON_VERSION_4;
    if (g_tray) Shell_NotifyIconW(NIM_SETVERSION, &n);
  } else if (what == NIM_DELETE) {
    g_tray = false;
  }
}

void OnTray(WPARAM wp, LPARAM lp) {
  switch (LOWORD(lp)) {
    case WM_CONTEXTMENU:
      ShowMenuAt(POINT{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
      return;
    case NIN_SELECT:
    case NIN_KEYSELECT:  // the window: on the desktop too, in front
      if (g_parked) OnCommand(IDM_DESKTOP);
      else BringToFront(g.hwnd);
      return;
  }
}

void OpenClipboardUrl() {
  if (!OpenClipboard(g.hwnd)) return;
  std::wstring text;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
      text = p;
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  text = Trim(text);
  if (!text.empty() && text.size() < 8192) Navigate(text);
}

void RecreateFont() {
  if (g.urlFont) DeleteObject(g.urlFont);
  g.urlFont = CreateFontW(-Scale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
  if (g.urlEdit) SendMessageW(g.urlEdit, WM_SETFONT, (WPARAM)g.urlFont, TRUE);
}

LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_KEYDOWN:
      if (wp == VK_RETURN) {
        int n = GetWindowTextLengthW(h);
        std::wstring text(n + 1, L'\0');
        GetWindowTextW(h, &text[0], n + 1);
        text.resize(n);
        ShowUrlBar(false);
        Navigate(text);
        return 0;
      }
      if (wp == VK_ESCAPE) {
        ShowUrlBar(false);
        return 0;
      }
      if (UINT cmd = KeyToCommand((UINT)wp, (lp >> 30) & 1)) {
        OnCommand(cmd);
        return 0;
      }
      break;
    case WM_SYSKEYDOWN:
      if (UINT cmd = KeyToCommand((UINT)wp, (lp >> 30) & 1)) {
        OnCommand(cmd);
        return 0;
      }
      break;
    case WM_CHAR:
      if (wp == L'\r' || wp == 27) return 0;  // no beep
      if (wp == 1) {                           // Ctrl+A
        SendMessageW(h, EM_SETSEL, 0, -1);
        return 0;
      }
      break;
    case WM_KILLFOCUS:
      PostMessageW(g.hwnd, WM_APP_HIDEURL, 0, 0);
      break;
  }
  return CallWindowProcW(g_editProc, h, m, wp, lp);
}

void PaintFrame(HDC dc) {
  RECT rc;
  GetClientRect(g.hwnd, &rc);
  int b = FrameWidth();
  if (b > 0) {
    HBRUSH br = CreateSolidBrush(g_active ? RGB(72, 72, 72) : RGB(28, 28, 28));
    RECT e;
    e = {0, 0, rc.right, b};                    FillRect(dc, &e, br);
    e = {0, rc.bottom - b, rc.right, rc.bottom}; FillRect(dc, &e, br);
    e = {0, b, b, rc.bottom - b};               FillRect(dc, &e, br);
    e = {rc.right - b, b, rc.right, rc.bottom - b}; FillRect(dc, &e, br);
    DeleteObject(br);
  }
  if (g.urlBar) {
    RECT bar{b, b, rc.right - b, b + UrlBarHeight()};
    FillRect(dc, &bar, g_barBrush);
  }
  RECT in = ContentRect();
  FillRect(dc, &in, (HBRUSH)GetStockObject(BLACK_BRUSH));
}

LRESULT HitTest(LPARAM lp) {
  if (g.fullscreen) return HTCLIENT;
  POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  ScreenToClient(g.hwnd, &pt);
  RECT rc;
  GetClientRect(g.hwnd, &rc);
  int b = FrameWidth();
  int c = std::max(b, Scale(16));  // corner grab length along the edges
  bool L = pt.x < b, R = pt.x >= rc.right - b, T = pt.y < b, B = pt.y >= rc.bottom - b;
  if (T || B) {
    if (pt.x < c) return T ? HTTOPLEFT : HTBOTTOMLEFT;
    if (pt.x >= rc.right - c) return T ? HTTOPRIGHT : HTBOTTOMRIGHT;
    return T ? HTTOP : HTBOTTOM;
  }
  if (L || R) {
    if (pt.y < c) return L ? HTTOPLEFT : HTTOPRIGHT;
    if (pt.y >= rc.bottom - c) return L ? HTBOTTOMLEFT : HTBOTTOMRIGHT;
    return L ? HTLEFT : HTRIGHT;
  }
  return HTCAPTION;  // visible only before the page is up: drag anywhere
}

// Keeps the video area at g.aspect while the user drags the frame. Dragging a
// side changes the other dimension too: of the two sides across it, the one
// nearer the screen's edge stays put (#12), as with Alt+wheel (F-W2), so a
// window in a corner stays in it.
bool g_sizeRight = false, g_sizeBottom = false;  // the window's half of the screen when the drag began

void OnSizing(WPARAM edge, RECT* r) {
  if (!g.cfg.aspectLock || g.fullscreen) return;
  int b = FrameWidth(), extraW = 2 * b, extraH = 2 * b + UrlBarHeight();
  int cw = std::max(1, (int)(r->right - r->left) - extraW);
  int ch = std::max(1, (int)(r->bottom - r->top) - extraH);
  const double a = g.aspect;
  switch (edge) {
    case WMSZ_LEFT:
    case WMSZ_RIGHT: {
      LONG h = (LONG)std::lround(cw / a) + extraH;
      if (g_sizeBottom) r->top = r->bottom - h;
      else r->bottom = r->top + h;
      return;
    }
    case WMSZ_TOP:
    case WMSZ_BOTTOM: {
      LONG w = (LONG)std::lround(ch * a) + extraW;
      if (g_sizeRight) r->left = r->right - w;
      else r->right = r->left + w;
      return;
    }
    default:
      break;
  }
  if ((double)cw / ch > a) ch = (int)std::lround(cw / a);
  else cw = (int)std::lround(ch * a);
  if (edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT) r->left = r->right - cw - extraW;
  else r->right = r->left + cw + extraW;
  if (edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) r->top = r->bottom - ch - extraH;
  else r->bottom = r->top + ch + extraH;
}

void UpdateSystemMenu() {
  HMENU sys = GetSystemMenu(g.hwnd, FALSE);
  CheckMenuItem(sys, IDM_SYS_CLICKTHROUGH, MF_BYCOMMAND | (g.clickThrough ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(sys, IDM_SYS_TOPMOST, MF_BYCOMMAND | (g.cfg.topmost ? MF_CHECKED : MF_UNCHECKED));
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == g_taskbarCreated && g_taskbarCreated) {  // Explorer restarted
    TrayIcon(NIM_ADD);
    return 0;
  }
  switch (msg) {
    case WM_NCCALCSIZE:
      if (wp) return 0;  // client area == whole window (no caption, no border)
      break;
    case WM_NCHITTEST:
      return HitTest(lp);
    case WM_NCLBUTTONDBLCLK:
      if (wp == HTCAPTION) return 0;
      break;
    case WM_NCRBUTTONUP:
      ShowMenuAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
      return 0;
    case WM_CONTEXTMENU: {
      POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (pt.x == -1 && pt.y == -1) {
        RECT r;
        GetWindowRect(hwnd, &r);
        pt = {r.left + Scale(12), r.top + Scale(12)};
      }
      ShowMenuAt(pt);
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
      int b = FrameWidth();
      mm->ptMinTrackSize.x = (int)(Scale(kMinW) * g_picture) + 2 * b;  // G-2: smaller off the screens
      mm->ptMinTrackSize.y = (int)(Scale(kMinH) / 2 * g_picture) + 2 * b + UrlBarHeight();
      return 0;
    }
    case WM_ENTERSIZEMOVE: {
      RECT wr;
      GetWindowRect(hwnd, &wr);
      ScreenHalf(wr, WorkArea(), &g_sizeRight, &g_sizeBottom);
      break;
    }
    case WM_SIZING:
      OnSizing(wp, reinterpret_cast<RECT*>(lp));
      return TRUE;
    case WM_SIZE:
      if (g.ctrl) {
        UpdatePageVisible();
        UpdateMemoryTarget();
      }
      Layout();
      return 0;
    case WM_MOVE:
      if (g.ctrl) g.ctrl->NotifyParentWindowPositionChanged();
      return 0;
    case WM_WINDOWPOSCHANGED:
      if (!IsIconic(hwnd) && !g.fullscreen) {
        GetWindowRect(hwnd, &g.normalRect);
        if (g_parked) {  // saved where it was on the desktop, at its size now (on the desktop: G-2)
          RECT& n = g.normalRect;
          SIZE page = DeskPage();
          int b = FrameWidth();
          n = RECT{g_deskAt.x, g_deskAt.y, g_deskAt.x + page.cx + 2 * b, g_deskAt.y + page.cy + 2 * b + UrlBarHeight()};
        }
      }
      break;  // DefWindowProc sends WM_SIZE / WM_MOVE
    case WM_DISPLAYCHANGE:
      if (g_parked) {  // the screens changed: still right of them all
        POINT p = ParkAt();
        SetWindowPos(hwnd, nullptr, p.x, p.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      }
      break;
    case WM_APP_TRAY:
      OnTray(wp, lp);
      return 0;
    case WM_DPICHANGED: {
      g.dpi = HIWORD(wp);
      auto* r = reinterpret_cast<RECT*>(lp);
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      RecreateFont();
      Layout();
      if (g_picture != 1.0)  // G-2: WebView2 does not follow the screen's scale now
        if (auto c3 = g.ctrl.As<ICoreWebView2Controller3>())
          c3->put_RasterizationScale(g.dpi / 96.0 * g_picture);
      return 0;
    }
    case WM_ACTIVATE:
      g_active = LOWORD(wp) != WA_INACTIVE;
      InvalidateRect(hwnd, nullptr, FALSE);
      // TrimInBackground: the user works in another window and only glances
      // at Float. After 15 s the page's memory target goes LOW (as when
      // minimized); it returns to NORMAL as soon as Float is activated.
      KillTimer(hwnd, kIdleTimer);
      if (g_active) {
        if (g.background) {
          g.background = false;
          UpdateMemoryTarget();
        }
      } else if (g.cfg.trimInBackground && g_vrUse != 1) {  // in use in VR: counted from its end
        SetTimer(hwnd, kIdleTimer, 15000, nullptr);
      }
      break;
    case WM_SETFOCUS:
      if (g.urlBar) SetFocus(g.urlEdit);
      else if (g.ctrl) g.ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      if (UINT cmd = KeyToCommand((UINT)wp, (lp >> 30) & 1)) {
        OnCommand(cmd);
        return 0;
      }
      break;
    case WM_SYSCOMMAND:
      switch (wp & 0xFFF0) {
        case SC_KEYMENU:
          if (lp == 0) return 0;  // a lone Alt press must not open the window menu
          break;
        case SC_MAXIMIZE:
          return 0;
        case IDM_SYS_CLICKTHROUGH: if (!kVrEdition) SetClickThrough(!g.clickThrough); return 0;
        case IDM_SYS_TOPMOST: if (!kVrEdition) SetTopmost(!g.cfg.topmost); return 0;
        case IDM_SYS_RESETPOS: {
          if (g_parked) return 0;  // FloatVR off the screens
          if (g.fullscreen) ToggleFullscreen(false);
          RECT r = DefaultRect();
          SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                       SWP_NOZORDER);
          return 0;
        }
      }
      break;
    case WM_HOTKEY:
      if (wp == kHotkeyId) SetClickThrough(!g.clickThrough);
      return 0;
    case WM_CTLCOLOREDIT:
      SetTextColor((HDC)wp, RGB(240, 240, 240));
      SetBkColor((HDC)wp, kBarColor);
      return (LRESULT)g_barBrush;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      PaintFrame(dc);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_APP_CMD:
      OnCommand((UINT)wp);
      return 0;
    case WM_APP_MENU: {
#ifdef FLOAT_SELFTEST
      if (SelfTestMenuAsked()) return 0;
#endif
      POINT pt;
      GetCursorPos(&pt);
      ShowMenuAt(pt);
      return 0;
    }
    case WM_APP_HIDEURL:
      if (g.urlBar && GetFocus() != g.urlEdit) ShowUrlBar(false);
      return 0;
    case WM_APP_UPDATE:
      UpdateOnResult(lp);
      return 0;
    case WM_APP_VRFRAME:
      VrFrame();
      return 0;
    case WM_APP_HOTKEYFAIL:
      MessageBoxW(hwnd,
                  L"ショートカット Ctrl+Alt+F を登録できませんでした（他のアプリが使用中です）。\n"
                  L"クリックスルーを解除するには、タスクバーのボタンを Shift+右クリックして\n"
                  L"「クリックスルー」を選んでください。",
                  kAppName, MB_OK | MB_ICONINFORMATION);
      return 0;
    case WM_APP_INITFAIL: {
      HRESULT hr = (HRESULT)wp;
#ifdef FLOAT_SELFTEST
      if (SelfTestInitFailed(hr)) {
        DestroyWindow(hwnd);
        return 0;
      }
#endif
      if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
        if (MessageBoxW(hwnd,
                        L"Microsoft Edge WebView2 ランタイムが見つかりません。\n"
                        L"（Windows 11 と最新の Windows 10 には標準で入っています）\n\n"
                        L"ダウンロードページを開きますか？",
                        kAppName, MB_YESNO | MB_ICONWARNING) == IDYES) {
          ShellExecuteW(nullptr, L"open",
                        L"https://developer.microsoft.com/microsoft-edge/webview2/",
                        nullptr, nullptr, SW_SHOWNORMAL);
        }
      } else if (hr == HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)) {
        MessageBoxW(hwnd, L"WebView2Loader.dll が Float.exe と同じフォルダーにありません。",
                    kAppName, MB_OK | MB_ICONERROR);
      } else if (hr == HRESULT_FROM_WIN32(ERROR_INVALID_STATE)) {
        // The other Float window (video / Discord) runs the shared browser with other
        // arguments: Float.ini's MemorySaver, MediaBufferMB or BrowserArgs changed since it opened.
        MessageBoxW(hwnd,
                    L"もう一方の Float の窓（動画／Discord）と WebView2 の設定が違うため開けません。\n"
                    L"Float.ini の MemorySaver・MediaBufferMB・BrowserArgs を変えたときは、\n"
                    L"両方の窓を閉じてから開き直してください。",
                    kAppName, MB_OK | MB_ICONWARNING);
      } else {
        wchar_t text[160];
        wsprintfW(text, L"WebView2 を初期化できませんでした。\nエラー: 0x%08X", (unsigned)hr);
        MessageBoxW(hwnd, text, kAppName, MB_OK | MB_ICONERROR);
      }
      DestroyWindow(hwnd);
      return 0;
    }
    case WM_APP_REINIT:
      BrowserShutdown();
      BrowserInit();
      return 0;
    case WM_TIMER:
      if (VrTimer((UINT)wp)) return 0;
      if (wp == kSettleTimer) {
        KillTimer(hwnd, kSettleTimer);
        if (g.cfg.trimAfterLoad && !g.memLow) TrimProcessTree();
        return 0;
      }
      if (wp == kIdleTimer) {
        KillTimer(hwnd, kIdleTimer);
        g.background = !g_active && g_vrUse != 1;
        UpdateMemoryTarget();
        return 0;
      }
      if (wp == kTrimTimer) {
        KillTimer(hwnd, kTrimTimer);
        g.trimNow = g.fitShown;
        UpdateMemoryTarget();
        return 0;
      }
#ifdef FLOAT_SELFTEST
      SelfTestTimer((UINT)wp);
      return 0;
#else
      break;
#endif
    case WM_COPYDATA: {  // a link from the Discord window: opened here
      auto* cd = reinterpret_cast<const COPYDATASTRUCT*>(lp);
      if (g.discord || !cd || cd->dwData != kCopyUrl || !cd->lpData || cd->cbData < 2 || cd->cbData > 16384)
        break;
      const wchar_t* text = static_cast<const wchar_t*>(cd->lpData);
      std::wstring url = Trim(std::wstring(text, wcsnlen(text, cd->cbData / sizeof(wchar_t))));
      if (discord::HostOf(url).empty()) return FALSE;  // http(s) only
      if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
      Navigate(url);
      return TRUE;
    }
    case WM_CLOSE:
      ConfigSave();
      DestroyWindow(hwnd);
      return 0;
    case WM_ENDSESSION:  // Windows restarting or shutting down: no WM_CLOSE comes (#11)
      if (wp) ConfigSave();
      return 0;
    case WM_DESTROY:
      if (g.hotkey) UnregisterHotKey(hwnd, kHotkeyId);
      g_closing = true;
      TrayIcon(NIM_DELETE);
      VrStop();
      BrowserShutdown();
      g.hwnd = nullptr;
#ifdef FLOAT_SELFTEST
      PostQuitMessage(g_selftestExit);
#else
      PostQuitMessage(0);
#endif
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

RECT WebViewRect() { return ContentRect(); }

void WindowVrChanged() {
  if (!kVrEdition || !g.hwnd) return;
  if (!VrActive()) g_onDesk = false;  // next time in VR: off the screens again
  UpdatePark();
  UpdateTitle(nullptr);
  TrayIcon(NIM_MODIFY);
}

bool WindowParked() { return g_parked; }

// #13 P1: in VR, the laser, the trigger, the keyboard or the tab on Float is
// use, as the focus is on the desktop (FloatVR's window off the screens never
// has it). TrimInBackground's 15 s count from its end, or from VR's start.
void WindowVrUse(int use) {
  if (use == g_vrUse || !g.hwnd) return;
  int was = g_vrUse;
  g_vrUse = use;
  if (use == 1) {
    KillTimer(g.hwnd, kIdleTimer);
    if (g.background) {
      g.background = false;
      UpdateMemoryTarget();
    }
  } else if ((was == 1 || use == 0) && !g_active && g.cfg.trimInBackground && !g.background) {
    SetTimer(g.hwnd, kIdleTimer, 15000, nullptr);
  }
}
bool WindowOffTaskbar() { return g_offTaskbar; }

void WindowSetPicture(double k) {
  g_wantPicture = std::min(1.0, std::max(0.1, k));
  ApplyPicture();
}
double WindowPicture() { return g_picture; }
int WindowDeskPageWidth() { return DeskPage().cx; }
bool WindowTrayIcon() { return g_tray; }

// ---- the main window and the Discord window --------------------------------

namespace {

std::vector<std::wstring> g_handOff;  // links for the main window, sent outside WebView2's handlers

// Float.exe again (the other window), with these arguments.
bool StartFloat(const std::wstring& args) {
  wchar_t exe[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (!n || n >= MAX_PATH) return false;
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\" " + args;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  AllowSetForegroundWindow(pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

// To the main window if it is open, else a new one with it.
void SendToMain(const std::wstring& url) {
  if (HWND main = FindWindowW(kMainClass, nullptr)) {
    COPYDATASTRUCT cd{kCopyUrl, (DWORD)((url.size() + 1) * sizeof(wchar_t)), const_cast<wchar_t*>(url.c_str())};
    DWORD_PTR done = 0;
    if (SendMessageTimeoutW(main, WM_COPYDATA, (WPARAM)g.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &done) && done)
      return;
  }
  std::wstring arg;  // one argument: no quote or backslash can end it
  for (wchar_t c : url) arg += c == L'"' ? L"%22" : c == L'\\' ? L"%5C" : std::wstring(1, c);
  StartFloat(L"\"" + arg + L"\"");
}

}  // namespace

void HandOff(const std::wstring& url) {
  if (discord::HostOf(url).empty() || url.size() > 8000) return;
#ifdef FLOAT_SELFTEST
  if (!g.selftestDir.empty()) {  // recorded, not sent
    g.testHandOff = url;
    return;
  }
#endif
  if (g_handOff.size() < 8) g_handOff.push_back(url);
  PostMessageW(g.hwnd, WM_APP_CMD, IDM_HANDOFF, 0);
}

bool BringToFront(HWND w) {
  if (!w) return false;
  if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
  SetForegroundWindow(w);
  return true;
}

void OpenDiscord() {
  if (g.discord) {  // from the Discord window: the main window
    if (!BringToFront(FindWindowW(kMainClass, nullptr))) StartFloat(L"");
  } else if (!BringToFront(FindWindowW(kDiscordClass, nullptr))) {
    StartFloat(L"--discord");
  }
}

// ---------------------------------------------------------------------------

int Scale(int dip) { return MulDiv(dip, (int)g.dpi, 96); }

int FrameWidth() { return g.fullscreen ? 0 : Scale(g.cfg.frame); }

void Layout() {
  if (!g.hwnd) return;
  RECT rc;
  GetClientRect(g.hwnd, &rc);
  if (g.urlEdit && g.urlBar) {
    int b = FrameWidth(), pad = Scale(10);
    TEXTMETRICW tm{};
    HDC dc = GetDC(g.urlEdit);
    HGDIOBJ old = SelectObject(dc, g.urlFont);
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g.urlEdit, dc);
    int eh = tm.tmHeight + Scale(2);
    int top = b + (UrlBarHeight() - eh) / 2;
    MoveWindow(g.urlEdit, b + pad, top, std::max(0, (int)rc.right - 2 * (b + pad)), eh, TRUE);
  }
  if (g.ctrl) g.ctrl->put_Bounds(ContentRect());
  InvalidateRect(g.hwnd, nullptr, FALSE);
}

bool WindowCreate(int nCmdShow) {
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = g.inst;
  wc.hIcon = LoadIconW(g.inst, MAKEINTRESOURCEW(IDI_APP));
  wc.hIconSm = (HICON)LoadImageW(g.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = Class();
  if (!RegisterClassExW(&wc)) return false;

  g.dpi = GetDpiForSystem();
  g_barBrush = CreateSolidBrush(kBarColor);

  RECT r{g.cfg.x, g.cfg.y, g.cfg.x + g.cfg.w, g.cfg.y + g.cfg.h};
  if (g.cfg.w <= 0 || g.cfg.h <= 0 || !MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) r = DefaultRect();

  DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
  DWORD ex = g.cfg.topmost ? WS_EX_TOPMOST : 0;
  std::wstring title = std::wstring(kAppName) + (g.discord ? L" Discord" : L"");
  g.hwnd = CreateWindowExW(ex, Class(), title.c_str(), style, r.left, r.top, r.right - r.left, r.bottom - r.top,
                           nullptr, nullptr, g.inst, nullptr);
  if (!g.hwnd) return false;
  g.dpi = GetDpiForWindow(g.hwnd);

  // Windows 11: small rounded corners, no light border.
  SetCorners(kCornerSmall);
  COLORREF none = 0xFFFFFFFE;  // DWMWA_COLOR_NONE
  DwmSetWindowAttribute(g.hwnd, kDwmBorderColor, &none, sizeof(none));
  BOOL dark = TRUE;
  DwmSetWindowAttribute(g.hwnd, kDwmUseDarkMode, &dark, sizeof(dark));

  g.urlEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 0, 0, g.hwnd,
                              nullptr, g.inst, nullptr);
  g_editProc = (WNDPROC)SetWindowLongPtrW(g.urlEdit, GWLP_WNDPROC, (LONG_PTR)EditProc);
  SendMessageW(g.urlEdit, EM_SETLIMITTEXT, 8192, 0);
  RecreateFont();

  HMENU sys = GetSystemMenu(g.hwnd, FALSE);
  AppendMenuW(sys, MF_SEPARATOR, 0, nullptr);
  if (!kVrEdition) {
    AppendMenuW(sys, MF_STRING, IDM_SYS_CLICKTHROUGH, L"クリックスルー\tCtrl+Alt+F");
    AppendMenuW(sys, MF_STRING, IDM_SYS_TOPMOST, L"最前面に固定");
  }
  AppendMenuW(sys, MF_STRING, IDM_SYS_RESETPOS, L"位置とサイズをリセット");
  UpdateSystemMenu();
  if (kVrEdition) {
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    TrayIcon(NIM_ADD);
  }

  ApplyLayered();
  SetWindowPos(g.hwnd, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  ShowWindow(g.hwnd, nCmdShow);
  UpdateWindow(g.hwnd);
  GetWindowRect(g.hwnd, &g.normalRect);
  return true;
}

void SetTopmost(bool on) {
  g.cfg.topmost = on;
  SetWindowPos(g.hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  UpdateSystemMenu();
}

void SetOpacity(int percent) {
  g.cfg.opacity = std::max(20, std::min(100, percent));
  ApplyLayered();
}

void SetClickThrough(bool on) {
  if (on == g.clickThrough) return;
  if (on) {
    g.hotkey = RegisterHotKey(g.hwnd, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'F') != 0;
    if (!g.hotkey) PostMessageW(g.hwnd, WM_APP_HOTKEYFAIL, 0, 0);
  } else if (g.hotkey) {
    UnregisterHotKey(g.hwnd, kHotkeyId);
    g.hotkey = false;
  }
  g.clickThrough = on;
  ApplyLayered();
  UpdateSystemMenu();
  UpdateTitle(nullptr);
}

void ToggleFullscreen(bool byPage) {
  if (!g.fullscreen) {
    GetWindowRect(g.hwnd, &g.restoreRect);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    g.fullscreen = true;
    g.fullscreenByPage = byPage;
    SetCorners(kCornerNone);
    const RECT& m = mi.rcMonitor;
    SetWindowPos(g.hwnd, nullptr, m.left, m.top, m.right - m.left, m.bottom - m.top,
                 SWP_NOZORDER | SWP_FRAMECHANGED);
  } else {
    g.fullscreen = false;
    g.fullscreenByPage = false;
    SetCorners(kCornerSmall);
    const RECT& r = g.restoreRect;
    SetWindowPos(g.hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_FRAMECHANGED);
  }
  Layout();
}

void SetAspect(double aspect, bool resize) {
  if (!(aspect > 0.2 && aspect < 5.0)) return;
  g.aspect = aspect;
  if (!resize || !g.cfg.aspectLock) return;
  RECT c = ContentRect();
  int cw = g_picture != 1.0 ? DeskPage().cx : c.right - c.left;  // as on the desktop (G-2)
  ApplyContentSize(cw, (int)std::lround(cw / aspect));
}

void ResizeContent(double factor) {
  RECT c = ContentRect();
  int cw = (int)std::lround((c.right - c.left) * factor);
  int ch = g.cfg.aspectLock ? (int)std::lround(cw / g.aspect)
                            : (int)std::lround((c.bottom - c.top) * factor);
  ApplyContentSize(cw, ch);
}

void MoveToCorner(int corner) {
  if (g.fullscreen) ToggleFullscreen(false);
  RECT wr, wa = WorkArea();
  GetWindowRect(g.hwnd, &wr);
  int W = wr.right - wr.left, H = wr.bottom - wr.top, m = Scale(kEdgeGap);
  int x = (corner & 1) ? wa.right - m - W : wa.left + m;
  int y = (corner & 2) ? wa.bottom - m - H : wa.top + m;
  SetWindowPos(g.hwnd, nullptr, x, y, 0, 0, SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
}

void ShowUrlBar(bool show) {
  if (show) {
    if (!g.urlBar) {
      g.urlBar = true;
      Layout();
      ShowWindow(g.urlEdit, SW_SHOW);
    }
    bool real = StartsWithI(g.url, L"http") || StartsWithI(g.url, L"file:");
    SetWindowTextW(g.urlEdit, real ? g.url.c_str() : L"");
    SetFocus(g.urlEdit);
    SendMessageW(g.urlEdit, EM_SETSEL, 0, -1);
  } else if (g.urlBar) {
    g.urlBar = false;
    ShowWindow(g.urlEdit, SW_HIDE);
    Layout();
    if (GetForegroundWindow() == g.hwnd && g.ctrl)
      g.ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  }
}

void UpdateTitle(const wchar_t* pageTitle) {
  if (pageTitle) g_pageTitle = Trim(pageTitle);
  std::wstring t;
  if (g.clickThrough) t += L"[クリックスルー] ";
  if (!g_pageTitle.empty()) t += g_pageTitle + L" - ";
  t += kAppName;
  if (kVrEdition && g.discord) t += L" Discord";
  if (kVrEdition && VrWanted() && !VrActive()) t += L"（SteamVR の起動待ち）";
  SetWindowTextW(g.hwnd, t.c_str());
}

HMENU BuildMenu() {
  HMENU m = CreatePopupMenu();
  auto add = [](HMENU menu, UINT id, const wchar_t* text, bool checked = false, bool enabled = true) {
    AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0u) | (enabled ? 0u : MF_GRAYED), id, text);
  };
  auto sep = [](HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };

  BOOL canBack = FALSE, canFwd = FALSE;
  if (g.wv) {
    g.wv->get_CanGoBack(&canBack);
    g.wv->get_CanGoForward(&canFwd);
  }

  if (!UpdateTag().empty()) {
    add(m, IDM_UPDATE, (L"新しいバージョン " + UpdateTag() + L" をダウンロード...").c_str());
    sep(m);
  }
  if (kVrEdition) {  // FloatVR: VR first (the tray's menu)
    if (VrActive()) {
      add(m, IDM_DESKTOP, L"PC の画面にも出す", !g_parked);
      add(m, IDM_VR_RECENTER, L"VR：目の前に移動");
      add(m, IDM_VR_BENCH, VrBenching() ? L"VR：負荷を計測中…" : L"VR：負荷を計測（1 分）", VrBenching());
    } else {
      add(m, IDM_NONE, L"SteamVR の起動待ち（起動すると VR に出ます）", false, false);
    }
    sep(m);
  }
  add(m, IDM_OPENURL, L"URL を開く / 検索...\tCtrl+L");
  add(m, IDM_PASTEURL, L"クリップボードの URL を開く\tCtrl+Shift+V");
  if (!g.discord) {
    HMENU sites = CreatePopupMenu();
    for (size_t i = 0; i < g.cfg.sites.size(); ++i)
      add(sites, IDM_SITE_0 + (UINT)i, g.cfg.sites[i].first.c_str());
    if (!g.cfg.sites.empty()) sep(sites);
    add(sites, IDM_HOME_SITES, L"サイト一覧をホームにする", g.cfg.homeSites || !g.cfg.youtubeHome, g.cfg.youtubeHome);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sites, L"サイト");
  }
  add(m, IDM_DISCORD, g.discord ? L"動画の窓を開く" : L"Discord を開く（別の窓）");
  add(m, IDM_HOME, L"ホーム\tAlt+Home");
  add(m, IDM_BACK, L"戻る\tAlt+←", false, canBack);
  add(m, IDM_FORWARD, L"進む\tAlt+→", false, canFwd);
  add(m, IDM_RELOAD, L"再読み込み\tF5");
  if (ParseYouTube(g.url, nullptr))
    add(m, IDM_YT_SWITCH, IsPlayerUrl(g.url) ? L"YouTube の視聴ページで開く" : L"プレイヤーだけで開く（軽量）");
  sep(m);
  if (!g.discord) add(m, IDM_FIT, L"動画フィット\tF11", g.fit);
  add(m, IDM_MUTE, g.discord ? L"ミュート" : L"ミュート\tCtrl+M", g.muted);
  if (!kVrEdition) {  // the PiP window
    add(m, IDM_FULLSCREEN, L"全画面\tAlt+Enter", g.fullscreen);
    sep(m);
    add(m, IDM_TOPMOST, L"最前面に固定\tCtrl+T", g.cfg.topmost);
    if (!g.discord) add(m, IDM_ASPECT, L"縦横比を固定", g.cfg.aspectLock);
    HMENU op = CreatePopupMenu();
    for (int i = 0; i < 8; ++i) {
      int v = 100 - i * 10;
      wchar_t t[16];
      wsprintfW(t, L"%d%%", v);
      add(op, IDM_OPACITY_0 + i, t, (g.cfg.opacity + 5) / 10 * 10 == v);
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)op, L"不透明度\tCtrl+↑↓");
    HMENU pos = CreatePopupMenu();
    add(pos, IDM_CORNER_0 + 0, L"左上\tCtrl+1");
    add(pos, IDM_CORNER_0 + 1, L"右上\tCtrl+2");
    add(pos, IDM_CORNER_0 + 2, L"左下\tCtrl+3");
    add(pos, IDM_CORNER_0 + 3, L"右下\tCtrl+4");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pos, L"位置");
    HMENU size = CreatePopupMenu();
    add(size, IDM_SIZE_0 + 0, L"小 (320)");
    add(size, IDM_SIZE_0 + 1, L"中 (480)");
    add(size, IDM_SIZE_0 + 2, L"大 (640)");
    add(size, IDM_SIZE_0 + 3, L"特大 (960)");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)size, L"サイズ\tAlt+ホイール");
    add(m, IDM_CLICKTHROUGH, L"クリックスルー\tCtrl+Alt+F", g.clickThrough);
    sep(m);
    add(m, IDM_VR_TOGGLE,
        VrWanted() && !VrActive() ? L"VR（SteamVR）に表示（SteamVR の起動待ち）" : L"VR（SteamVR）に表示", VrWanted());
    if (VrActive()) add(m, IDM_VR_RECENTER, L"VR：目の前に移動");
    if (VrActive()) add(m, IDM_VR_BENCH, VrBenching() ? L"VR：負荷を計測中…" : L"VR：負荷を計測（1 分）", VrBenching());
    sep(m);
    add(m, IDM_FS_MONITOR, L"ページの全画面をモニター全体に", g.cfg.fullscreenToMonitor);
  } else {
    sep(m);
  }
  add(m, IDM_SETTINGS, L"設定ファイルを開く");
  sep(m);
  add(m, IDM_EXIT, kVrEdition ? L"終了\tCtrl+W" : L"閉じる\tCtrl+W");
  return m;
}

void ShowMenuAt(POINT pt) {
  HMENU m = BuildMenu();
  HWND before = GetForegroundWindow();
  SetForegroundWindow(g.hwnd);  // the menu closes when clicked away (the tray's too)
  UINT cmd = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0,
                                  g.hwnd, nullptr);
  DestroyMenu(m);
  PostMessageW(g.hwnd, WM_NULL, 0, 0);
  // FloatVR off the screens: the keys back to the window that had them (the game), not to an unseen one.
  if (g_parked && before && before != g.hwnd && cmd != IDM_DESKTOP) SetForegroundWindow(before);
  if (cmd) OnCommand(cmd);
}

namespace {

UINT AnyKeyToCommand(UINT vk, bool repeat) {
  bool ctrl = GetKeyState(VK_CONTROL) < 0;
  bool shift = GetKeyState(VK_SHIFT) < 0;
  bool alt = GetKeyState(VK_MENU) < 0;
  auto once = [repeat](UINT id) -> UINT { return repeat ? IDM_NONE : id; };

  if (ctrl && alt && !shift) return vk == 'F' ? once(IDM_CLICKTHROUGH) : 0;
  if (ctrl && !alt) {
    switch (vk) {
      case 'L': return IDM_OPENURL;
      case 'V': return shift ? once(IDM_PASTEURL) : 0;
      case 'T': return shift ? 0 : once(IDM_TOPMOST);
      case 'F': return shift || g.discord ? 0 : once(IDM_FIT);   // Discord: its search
      case 'M': return shift || g.discord ? 0 : once(IDM_MUTE);
      case 'W':
      case 'Q': return once(IDM_EXIT);
      case VK_UP: return IDM_OPACITY_UP;
      case VK_DOWN: return IDM_OPACITY_DOWN;
      case '1': case '2': case '3': case '4':
        return shift ? 0 : IDM_CORNER_0 + (vk - '1');
    }
    return 0;
  }
  if (alt && !ctrl && !shift) {
    switch (vk) {
      case VK_LEFT: return IDM_BACK;
      case VK_RIGHT: return IDM_FORWARD;
      case VK_HOME: return IDM_HOME;
      case VK_RETURN: return once(IDM_FULLSCREEN);
      case 'D': return IDM_OPENURL;
    }
    return 0;
  }
  if (!ctrl && !alt) {
    switch (vk) {
      case VK_F11: return g.discord ? 0 : once(IDM_FIT);
      case VK_F6: return IDM_OPENURL;
      case VK_F5: return IDM_RELOAD;
      case VK_BROWSER_BACK: return IDM_BACK;
      case VK_BROWSER_FORWARD: return IDM_FORWARD;
      case VK_BROWSER_HOME: return IDM_HOME;
      case VK_ESCAPE:
        if (g.urlBar || g.fit || (g.fullscreen && !g.fullscreenByPage)) return once(IDM_ESCAPE);
        return 0;
    }
  }
  return 0;
}

}  // namespace

UINT KeyToCommand(UINT vk, bool repeat) {
  UINT id = AnyKeyToCommand(vk, repeat);
  return kVrEdition && PipOnly(id) ? 0 : id;  // FloatVR: the key to the page
}

void OnCommand(UINT id) {
  if (kVrEdition && PipOnly(id)) return;  // FloatVR: no PiP window (float.js may still ask)
  switch (id) {
    case IDM_DESKTOP:  // FloatVR in VR: on the desktop too, or off the screens again
      if (!kVrEdition) return;
      if (g_onDesk && !g_parked) {
        g_onDesk = false;
        UpdatePark();
      } else {
        g_onDesk = true;
        UpdatePark(true);
        BringToFront(g.hwnd);
      }
      TrayIcon(NIM_MODIFY);
      return;
    case IDM_NONE: return;
    case IDM_OPENURL: ShowUrlBar(true); return;
    case IDM_PASTEURL: OpenClipboardUrl(); return;
    case IDM_HOME: NavigateHome(); return;
    case IDM_DISCORD: OpenDiscord(); return;
    case IDM_HANDOFF: {
      std::vector<std::wstring> urls;
      urls.swap(g_handOff);
      for (const auto& u : urls) SendToMain(u);
      return;
    }
    case IDM_HOME_SITES:  // and show the new start page
      g.cfg.homeSites = !g.cfg.homeSites;
      NavigateHome();
      return;
    case IDM_YT_SWITCH: SwitchYouTubePage(); return;
    case IDM_NAV_PENDING: NavigatePending(); return;
    case IDM_VR_WAIT:
      if (!VrWanted()) VrWait();
      return;
    case IDM_VR_START:
    case IDM_VR_TOGGLE: {
      if (id == IDM_VR_TOGGLE && VrWanted()) {  // shown, or waiting for SteamVR: off
        VrStop();
        g.cfg.vrOverlay = false;
        return;
      }
      if (id == IDM_VR_START && VrActive()) return;
      std::wstring error;
      if (VrStart(&error)) {
        g.cfg.vrOverlay = true;  // next start: VR again, with drawing kept on behind other windows
      } else {
        MessageBoxW(g.hwnd, (L"VR に表示できません。\n" + error).c_str(), kAppName, MB_OK | MB_ICONWARNING);
      }
      return;
    }
    case IDM_VR_RECENTER: VrRecenter(); return;
    case IDM_VR_BENCH: {
      std::wstring error;
      if (!VrBenchStart(&error))
        MessageBoxW(g.hwnd, (L"計測できません。\n" + error).c_str(), kAppName, MB_OK | MB_ICONWARNING);
      return;
    }
    case IDM_BACK: GoBack(); return;
    case IDM_FORWARD: GoForward(); return;
    case IDM_RELOAD: Reload(); return;
    case IDM_FIT: SetFit(!g.fit); return;
    case IDM_MUTE: SetMuted(!g.muted); return;
    case IDM_FULLSCREEN: ToggleFullscreen(false); return;
    case IDM_TOPMOST: SetTopmost(!g.cfg.topmost); return;
    case IDM_ASPECT:
      g.cfg.aspectLock = !g.cfg.aspectLock;
      SetAspect(g.aspect, true);
      return;
    case IDM_CLICKTHROUGH: SetClickThrough(!g.clickThrough); return;
    case IDM_FS_MONITOR: g.cfg.fullscreenToMonitor = !g.cfg.fullscreenToMonitor; return;
    case IDM_UPDATE: UpdateOpenPage(); return;
    case IDM_SETTINGS: {
      ConfigSave();
      std::wstring args = L"\"" + g.iniPath + L"\"";
      ShellExecuteW(g.hwnd, nullptr, L"notepad.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
      return;
    }
    case IDM_EXIT: PostMessageW(g.hwnd, WM_CLOSE, 0, 0); return;
    case IDM_ESCAPE:
      if (g.urlBar) ShowUrlBar(false);
      else if (g.fit) SetFit(false);
      else if (g.fullscreen) ToggleFullscreen(false);
      return;
    case IDM_OPACITY_UP: SetOpacity(g.cfg.opacity + 10); return;
    case IDM_OPACITY_DOWN: SetOpacity(g.cfg.opacity - 10); return;
    case IDM_GROW: ResizeContent(1.1); return;
    case IDM_SHRINK: ResizeContent(1.0 / 1.1); return;
    case IDM_APPLY_ASPECT: if (g.fitShown) SetAspect(g.aspect, true); return;
  }
  if (id >= IDM_OPACITY_0 && id < IDM_OPACITY_0 + 8) {
    SetOpacity(100 - (int)(id - IDM_OPACITY_0) * 10);
  } else if (id >= IDM_CORNER_0 && id < IDM_CORNER_0 + 4) {
    MoveToCorner((int)(id - IDM_CORNER_0));
  } else if (id >= IDM_SIZE_0 && id < IDM_SIZE_0 + 4) {
    static const int widths[] = {320, 480, 640, 960};
    if (g.fullscreen) ToggleFullscreen(false);
    int cw = Scale(widths[id - IDM_SIZE_0]);
    ApplyContentSize(cw, (int)std::lround(cw / (g.cfg.aspectLock ? g.aspect : 16.0 / 9.0)));
  } else if (id >= IDM_SITE_0 && id < IDM_SITE_0 + g.cfg.sites.size()) {
    Navigate(g.cfg.sites[id - IDM_SITE_0].second);
  }
}
