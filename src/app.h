// Shared state and module interfaces of Float.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "com.h"
#include "WebView2.h"
#if defined(__MINGW32__)
#include "wv2_uuids.h"
#endif

// ---------------------------------------------------------------------------
// Settings (Float.ini). Window geometry is stored in physical pixels.
// ---------------------------------------------------------------------------
struct Config {
  int x = 0, y = 0, w = 0, h = 0;  // w == 0: not saved yet -> default placement
  bool topmost = true;
  int opacity = 100;                // 20..100 (%)
  bool aspectLock = true;
  bool restoreLastUrl = true;
  bool fullscreenToMonitor = false;  // page fullscreen -> whole monitor
  bool devTools = false;
  int frame = 4;                    // resize border in DIPs (0..16)
  std::wstring homeUrl;             // empty: built-in start page
  std::wstring lastUrl;
  std::wstring searchUrl = L"https://www.youtube.com/results?search_query=%s";
  bool strictTracking = true;       // tracking prevention: strict (fewer ad/tracker frames)
  int bufferAhead = 30;             // seconds of video ahead (0 = no limit)
  int mediaBufferMb = 64;           // MB of video per MSE buffer, played data first to go (0 = Chromium's 150)
  bool hwDecodeOnly = true;         // hide codecs the GPU cannot decode (-> H.264)
  bool vrOverlay = false;           // show the window in SteamVR at start (vr.cpp)
  int vrWidth = 80;                 // overlay width in cm
  int vrDistance = 150;             // overlay distance in front of the headset in cm
  int vrAttach = 0;                 // where it stays: 0 in the room, 1 the left hand, 2 the right hand
  int vrHandWidth = 24;             // its width in cm on a hand
  std::wstring vrPlace;             // where it was put in the room (vr_pose.h text); empty: in front
  bool vrInGame = true;             // with the dashboard closed: the laser comes out when a controller points at it
  bool vrGlance = true;             // on a hand: shown while the wrist is turned up and looked at (like a watch)
  bool vrJapanese = true;           // romaji from SteamVR's keyboard converted by the system's Japanese IME
  bool vrYieldGpu = true;           // FloatVR in VR: Chromium's GPU work below the game's (G-3)
  int vrMaxFps = 30;                // FloatVR: at most this many new pictures a second to SteamVR (0 = every frame; G-4)
  bool vrRestAway = true;           // FloatVR: the page not drawn while out of sight 2 s and not in use (#13 P1)
  int vrPixelDensity = 100;         // FloatVR: the page's pixels in VR, % of the headset's density (0 = the window's; G-2)
  int maxVideoHeight = 720;         // highest video resolution a page is offered (0 = no limit)
  bool trimInFit = true;            // memory target LOW while only the video is shown
  bool throttleInFit = true;        // hidden page's animation frames at 1/s while fitted
  bool trimInBackground = true;     // memory target LOW once another window has the focus for 15 s
  bool trimAfterLoad = true;        // trim the helper processes 10 s after a page has loaded
  bool memorySaver = true;          // fold WebView2 helper processes together (see browser.cpp)
  bool youtubePlayer = true;        // YouTube videos in Float's player-only page (player.html)
  bool youtubeHome = true;          // YouTube home / search in Float's light page (ythome.html)
  bool homeSites = false;           // StartPage=sites: the [Sites] list is the start page, not the light page
  bool youtubeClean = true;         // YouTube pages: no ads/promos/Shorts shelves, no hover previews
  bool blockAds = true;             // ad and tracking requests answered locally (browser.cpp)
  bool updateCheck = true;          // ask GitHub for a newer release once per start (update.cpp)
  std::wstring updateNotified;      // the newest release the in-page notice has told about
  std::wstring browserArgs;         // appended to the WebView2 command line
  std::vector<std::pair<std::wstring, std::wstring>> sites;  // name, url
};

struct App {
  HINSTANCE inst = nullptr;
  HWND hwnd = nullptr;
  HWND urlEdit = nullptr;
  HFONT urlFont = nullptr;
  UINT dpi = 96;

  Config cfg;
  std::wstring iniPath;
  std::wstring dataDir;      // WebView2 user data folder
  std::wstring startUrl;     // from the command line
  bool startFit = false;     // --fit
  bool startVr = false;      // --vr
  bool discord = false;      // --discord: the Discord window (discord.h), its own [Discord] settings

  ComPtr<ICoreWebView2Environment> env;
  ComPtr<ICoreWebView2Controller> ctrl;
  ComPtr<ICoreWebView2> wv;
  std::wstring url;          // current document URL

  bool fit = false;          // video-fit mode (sticky across navigations)
  bool fitShown = false;     // the page reported a fitted video (fit:1)
  bool trimNow = false;      // ... and it has been shown long enough to trim the rest
  bool memLow = false;       // memory target currently LOW
  bool background = false;   // another window has had the focus for a while (TrimInBackground)
  bool clickThrough = false;
  bool muted = false;
  bool fullscreen = false;   // window covers the monitor
  bool fullscreenByPage = false;
  bool urlBar = false;
  bool hotkey = false;       // global click-through hotkey registered
  RECT restoreRect{};        // geometry before fullscreen
  RECT normalRect{};         // last geometry while neither minimized nor fullscreen
  double aspect = 16.0 / 9.0;

#ifdef FLOAT_SELFTEST
  std::wstring selftestDir;
  bool selftestPeer = false;  // --selftest-peer <dir>: the main window beside the Discord window's self-test
  bool memtest = false;      // --memtest: playback memory benchmark instead of the self-test
  bool testProductDefaults = false;  // --product-defaults: use fresh profile defaults
  bool testSaver = false;    // --saver: keep MemorySaver on in --memtest runs
  bool testMemLow = false;   // --mem-low: memory usage target LOW while playing
  bool testHw = false;       // --hw-only: keep HardwareDecodeOnly on in --memtest runs
  int testAhead = -1;        // --ahead N: optional BufferAhead override
  bool testBackground = false;  // --background: with --page, measure after the window lost the focus
  bool testPage = false;     // --page: a browsing page (no video wait, no fit; hovers thumbnails)
  bool testProfile = false;  // --profile: CPU profile of the page while sampling
  int testThrottle = -1;     // --throttle 0|1: optional ThrottleInFit override
  int testYouTubePlayer = -1;  // --yt-player 0|1: optional YouTubePlayer override
  int testBrowse = -1;       // --browse-opt 0|1: optional YouTubeClean + BlockAds override
  int testYouTubeHome = -1;  // --yt-home 0|1: optional YouTubeHome override
  int testMaxHeight = -1;    // --max-height N: optional MaxVideoHeight override
  bool testStrict = false;   // --strict: strict tracking prevention in --memtest runs
  int testHwDecode = -1;     // --hw-decode 0|1: optional HardwareDecodeOnly override (after the defaults)
  int testMediaBuffer = -1;  // --media-buffer N: optional MediaBufferMB override
  int testTrim = -1;         // --trim 0|1: optional TrimInFit + TrimInBackground + TrimAfterLoad override
  int testMinutes = 0;       // --minutes N: a long --memtest run, one sample every 10 s for N minutes
  bool testVrCapture = false;  // --vr-capture: --memtest with the VR capture on (no SteamVR), from playback on
  bool testVrAway = false;     // --vr-away: ... as if out of the headset's sight (no copies)
  bool testWithDiscord = false;  // --with-discord: --memtest with the Discord window open beside (#13)
  std::wstring testArgs;     // --browser-args
  std::wstring testHandOff;  // the Discord window's last link for the main window (not sent in tests)
#endif
};
extern App g;

// Custom window messages.
// Work triggered from inside WebView2 event handlers is posted back to the
// window procedure so that no nested message loop runs inside a handler.
enum : UINT {
  WM_APP_CMD = WM_APP + 1,  // wParam = IDM_* command
  WM_APP_MENU,              // show the menu at the cursor
  WM_APP_HIDEURL,           // hide the URL bar
  WM_APP_INITFAIL,          // wParam = HRESULT
  WM_APP_REINIT,            // recreate WebView2 after the browser process died
  WM_APP_HOTKEYFAIL,        // could not register the click-through hotkey
  WM_APP_UPDATE,            // lParam = the update check's result (update.cpp)
  WM_APP_VRFRAME,           // a new frame of the window for SteamVR (vr.cpp, posted by FrameArrived)
  WM_APP_TRAY,              // FloatVR's tray icon (NOTIFYICON_VERSION_4: lParam's low word = the event)
};
// WM_COPYDATA's dwData: a URL for the main window (from the Discord window's links).
const ULONG_PTR kCopyUrl = 0x466C7455;  // 'FltU'
// G-1: FloatVR.exe, the VR-only edition from the same source (FLOAT_VR_EDITION).
// Shown in SteamVR from the start; while it is, the desktop window is kept off
// the screens and reached from a tray icon. The PiP features are not in it.
// Its own FloatVR.ini and WebView2 data, window classes and overlay keys, so
// that it runs beside Float.exe.
#ifdef FLOAT_VR_EDITION
constexpr bool kVrEdition = true;
const wchar_t kAppName[] = L"FloatVR";
const wchar_t kMainClass[] = L"FloatVRWindow";
const wchar_t kDiscordClass[] = L"FloatVRDiscordWindow";
#else
constexpr bool kVrEdition = false;
const wchar_t kAppName[] = L"Float";
// Window classes: the main window (video) and the Discord window, one of each found by them.
const wchar_t kMainClass[] = L"FloatPiPWindow";
const wchar_t kDiscordClass[] = L"FloatDiscordWindow";
#endif
const UINT kTrimTimer = 7;  // WM_TIMER id: fitted long enough -> memory target LOW
const UINT kIdleTimer = 8;  // WM_TIMER id: in the background long enough -> memory target LOW
const UINT kSettleTimer = 9;  // WM_TIMER id: a page finished loading a while ago -> trim helpers

// ---- config.cpp ----
void ConfigInit();            // resolves paths and loads Float.ini
void ConfigSave();
int ConfigSaves();  // how many times ConfigSave ran (the self-test)
void EnsureUnicodeIni(const std::wstring& path);  // a new or empty settings file gets the BOM

// ---- window.cpp ----
bool WindowCreate(int nCmdShow);
// vr.cpp: shown in VR, or not any more. FloatVR (G-1): the desktop window off the
// screens while it is (unless the tray's "on the desktop too"), back when not.
void WindowVrChanged();
bool WindowParked();  // FloatVR: the desktop window is off the screens
// #13 P1: Float used in VR (the laser, the trigger, the keyboard, the tab) as
// if active on the desktop: 1 in use, 0 not, -1 not in VR (TrimInBackground).
void WindowVrUse(int use);
bool WindowOffTaskbar();  // ... and its taskbar button is taken away
// G-2, FloatVR off the screens: the page drawn at this share (0.1..1) of its
// pixels on the desktop, its CSS size the same. 1 on the desktop.
void WindowSetPicture(double k);
double WindowPicture();       // the share now
int WindowDeskPageWidth();    // the page's width on the desktop (physical pixels)
bool WindowTrayIcon();  // FloatVR: its tray icon is there
HMENU BuildMenu();    // the menu (the window's right click, the tray icon)
int  Scale(int dip);          // DIPs -> pixels for the current DPI
int  FrameWidth();            // current resize border in pixels
void Layout();
RECT WebViewRect();  // where WebView2 sits in the client area (inside the resize border)
void HandOff(const std::wstring& url);  // the Discord window: a link for the main window (started if not running)
void OpenDiscord();                     // the Discord window: started, or brought to the front
bool BringToFront(HWND w);              // another Float window (restored if minimized)

// gpustats.cpp: GPU use of Float's processes (G-0; pdh.dll loaded only then)
namespace vrbench { struct GpuUse; struct Proc; struct Phase; }
bool GpuStatsOpen();
void GpuStatsClose();
// Since the last one; hosts: those of pids that are Float's own (their VRAM also apart).
bool GpuStatsSample(const std::vector<DWORD>& pids, vrbench::GpuUse* out, const std::vector<DWORD>& hosts = {});
// G-3: the GPU scheduler's priority class of a process (D3DKMT_SCHEDULINGPRIORITYCLASS:
// 1 below normal, 2 normal); GpuPriority -1 if unknown.
const int kGpuBelowNormal = 1, kGpuNormal = 2;
// *error, if they fail: OpenProcess's error (above 0) or D3DKMT's NTSTATUS (below 0).
bool GpuSetPriority(DWORD pid, int priorityClass, long* error = nullptr);
int GpuPriority(DWORD pid, long* error = nullptr);
std::vector<DWORD> FloatProcesses();  // browser.cpp: Float and its browser's processes
// #13 P0: both Float windows' processes (the shared browser's once); with counters, their memory and CPU.
std::vector<vrbench::Proc> FloatProcessSet(bool counters);
DWORD BrowserGpuProcess();            // browser.cpp: the browser's GPU process, or 0

// vr.cpp: the window as a SteamVR overlay
bool VrStart(std::wstring* error);
void VrStop();
void VrRecenter();
bool VrActive();
bool VrWanted();  // active, or waiting for SteamVR to start
void VrWait();    // VR on without starting SteamVR: shown once it runs
bool VrTimer(UINT id);  // true if it was the VR timer
void VrFrame();         // WM_APP_VRFRAME
// D-2: a notification from the Discord page. In VR: shown there (true: handled,
// not on the desktop too); otherwise false (Windows shows it).
bool VrNotify(ICoreWebView2Notification* n, const std::wstring& title, const std::wstring& body);
bool VrCaptureTestStart(std::wstring* error);
// G-0: 40 s of Float shown and hidden in turn, SteamVR's frame timings and the
// GPU use of Float's processes; a JSON file next to Float.ini and a card in VR.
bool VrBenchStart(std::wstring* error);
bool VrBenching();
bool VrGpuYielded();  // G-3: Chromium's GPU process now is below normal (set by FloatVR; Windows does not let it be read)
// #13 P1: the page is not to be drawn now (out of sight in VR and not in use, or
// hidden for the measurement): UpdatePageVisible hides it.
bool VrPageResting();
void VrPageDrawn();  // float.js "vdrawn": the page has been drawn since it was shown again

// update.cpp: once per start, is there a newer release?
void UpdateCheckStart(DWORD delayMs);
void UpdateOnResult(LPARAM result);       // WM_APP_UPDATE
const std::wstring& UpdateTag();          // the newer release's tag, or ""
const std::wstring& UpdateStatus();       // what the check did (self-test)
void UpdateOpenPage();                    // its release page, in the default browser
std::wstring VrCaptureTestResult();
// Self-test: as if the headset did not see the window (V-4: its texture is not updated).
void VrTestAway(bool away);
// Self-test (#13 P1): the page rests (VrPageResting); the capture's frames: arrived, copied.
void VrTestCounts(unsigned* arrived, unsigned* copied);
// Self-test (#13 P2): the capture's pool let go after resting this long (0: a minute);
// the capture now as JSON: {"paused", "interval" (MinUpdateInterval works), "intervalMs"}.
void VrTestRestRelease(unsigned ms);
std::wstring VrTestCapture();
#ifdef FLOAT_SELFTEST
// ... the first picture copied after it rested: ms after waking (-1: none yet), its middle pixel,
// whether float.js said the page was drawn first (else 1 s went by).
long VrTestWoke(DWORD* pixel, bool* drawn);
#endif
// Self-test: the system's Japanese IME asked for kanji (V-3f), then its answer as JSON.
void VrTestKanjiStart(const std::wstring& reading);
std::wstring VrTestKanjiResult();
// Self-test: a laser event (VREvent_Mouse* / ScrollDiscrete, overlay coordinates) as if from SteamVR.
bool VrTestPointer(UINT type, float x, float y, float scrollY);
bool VrRightClicked();  // #8: a right click from the VR laser (a long press) just now
void VrShowMenu();      // #9: Float's menu in VR, where the laser pressed
// Self-test: the VR menu's items ("|" between, "-" after a greyed one); use >= 0 uses that one first.
std::wstring VrTestMenu(int use);
// A text field clicked in the page ("edit:" message from float.js, without the prefix).
void VrOnEdit(const std::wstring& m);
// #13: the page's video while the VR load is measured (float.js "vstats:", without the prefix).
void VrBenchVideo(const std::wstring& m);
// Self-test: what SteamVR's keyboard was opened for ("edit:1:<text>" / "none"), then its Done with text.
std::wstring VrTestKeyboard(const std::wstring& text);
// Self-test (#13 P0): the VR load measurement at a quicker pace (0.3 s, then 6 phases of 3 s,
// 0.8 s to settle), in VR or the capture alone; its phases (shown, away, hidden: 3), the file written.
bool VrTestBench(std::wstring* error);
const vrbench::Phase* VrTestBenchPhases();
std::wstring VrTestBenchFile();
// Self-test: the VR notification's picture (RGBA, w x h).
std::vector<uint8_t> VrTestToast(const std::wstring& title, const std::wstring& body, const std::wstring& hint,
                                 int* w, int* h);
void SetTopmost(bool on);
void SetOpacity(int percent);
void SetClickThrough(bool on);
void ToggleFullscreen(bool byPage);
void SetAspect(double aspect, bool resize);
void ResizeContent(double factor);  // keeps the anchored corner in place
void MoveToCorner(int corner);      // 0 TL, 1 TR, 2 BL, 3 BR
void ShowUrlBar(bool show);
void ShowMenuAt(POINT screenPt);
UINT KeyToCommand(UINT vk, bool repeat);  // 0 = not a Float shortcut
void OnCommand(UINT id);
void UpdateTitle(const wchar_t* pageTitle);  // nullptr = keep the page title

// ---- browser.cpp ----
void BrowserInit();
void BrowserShutdown();
void Navigate(const std::wstring& input);  // URL, path or search words
void NavigateHome();
// YouTube's service worker: removed (with its caches, not cookies), then `then`
// runs; and whether YouTube's pages may register it (no, except in a self-test).
void ClearYouTubeWorker(void (*then)());
void BlockYouTubeWorker(bool on);
void GoBack();
void GoForward();
void Reload();
void SetFit(bool on);
void SetMuted(bool on);
void RunScript(const wchar_t* js);
void SwitchYouTubePage();      // player page <-> YouTube watch page for the same video
void NavigatePending();        // a navigation queued from inside an event handler
void OnFitShown(bool shown);   // the page fitted (or released) a video
void UpdateMemoryTarget();     // LOW while minimized or fitted, else NORMAL
// Working sets of Float, and of the WebView2 processes unless the other Float
// window uses them (#13 P1). How many processes were trimmed.
int TrimProcessTree();
void UpdatePageVisible();      // the page drawn: not minimized, not resting in VR (#13 P1)
extern const wchar_t kMemoryLowProp[];  // on a window whose memory target is LOW (the other window reads it)
std::wstring HomeHtml();
std::wstring BrowserArguments();  // the WebView2 command line Float uses

// ---- util.cpp ----
// A YouTube video or playlist named by a URL.
struct YouTubeRef {
  std::wstring id;    // 11 characters, empty for a playlist alone
  std::wstring list;  // playlist id (PL..., UU..., OLAK..., FL...), may be empty
  int start = 0;      // seconds
};
extern const wchar_t kPlayerPrefix[];  // https://float.example/
bool ParseYouTube(const std::wstring& url, YouTubeRef* ref);  // watch, youtu.be, shorts, live, embed, playlist, player page
bool IsPlayerUrl(const std::wstring& url);
std::wstring PlayerUrl(const YouTubeRef& r);
std::wstring WatchUrl(const YouTubeRef& r);
extern const wchar_t kLightPrefix[];  // https://www.youtube.com/_float/
bool IsLightUrl(const std::wstring& url);
// YouTube's home, search results, subscriptions or a channel -> Float's light page; else "".
std::wstring LightUrl(const std::wstring& url);
std::wstring Trim(const std::wstring& s);
std::wstring NormalizeInput(const std::wstring& input, const std::wstring& searchUrl);
std::wstring MakeSearchUrl(const std::wstring& words, const std::wstring& searchUrl);
std::wstring LoadTextResource(int id);
std::wstring HtmlEscape(const std::wstring& s);
std::wstring ExeDir();
bool StartsWithI(const std::wstring& s, const wchar_t* prefix);
// Joins browser command-line fragments. --enable-features / --disable-features
// lists are merged (Chromium reads only the last copy of a switch) and a later
// fragment overrides an earlier one for the same feature.
std::wstring MergeBrowserArgs(const std::vector<std::wstring>& parts);

// ---- selftest.cpp ----
#ifdef FLOAT_SELFTEST
void SelfTestConfig();        // redirects ini/data into the test folder
void SelfTestStart();
void SelfTestOnNavigation();
bool SelfTestLightHome404();
int SelfTestLightHomeReloads();   // light pages reloaded after a 404 (browser.cpp)
// What the security tests check (S-2, S-3), recorded by browser.cpp's handlers.
struct SelfTestSecurityLog {
  int downloads = 0;          // downloads a page started (each cancelled)
  std::wstring downloadPath;  // where the last one would have been saved
  int asked = 0;              // permissions a page asked for
  std::wstring allowed;       // ... and those allowed other than autoplay ("kind,")
};
SelfTestSecurityLog& SelfTestSecurity();
std::string SelfTestSecurityPage();  // https://float.example/selftest
void SelfTestOnMessage(const std::wstring& msg);
bool SelfTestMenuAsked();  // Float's menu asked for: true to leave it out (counted)
void SelfTestTimer(UINT id);
bool SelfTestInitFailed(HRESULT hr);  // WebView2 did not start: in the results, no message box
extern int g_selftestExit;
#endif
