// Float - a tiny always-on-top (PiP) browser for video sites.
//
//   Float.exe [--fit] [--vr] [URL | search words]
//   Float.exe --discord [--vr]     the Discord window (discord.h)
//
// One Win32 window hosting the WebView2 runtime that ships with Windows.
#include "app.h"

#include <shellapi.h>

App g;

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int nCmdShow) {
  g.inst = inst;

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  for (int i = 1; argv && i < argc; ++i) {
    std::wstring a = argv[i];
    if (a == L"--fit") {
      g.startFit = true;
    } else if (a == L"--vr") {
      g.startVr = true;
    } else if (a == L"--discord") {
      g.discord = true;
#ifdef FLOAT_SELFTEST
    } else if (a == L"--selftest" && i + 1 < argc) {
      g.selftestDir = argv[++i];
    } else if (a == L"--selftest-peer" && i + 1 < argc) {
      g.selftestDir = argv[++i];
      g.selftestPeer = true;
    } else if (a == L"--memtest" && i + 1 < argc) {  // --memtest <dir> URL
      g.selftestDir = argv[++i];
      g.memtest = true;
    } else if (a == L"--browser-args" && i + 1 < argc) {
      g.testArgs = argv[++i];
    } else if (a == L"--product-defaults") {
      g.testProductDefaults = true;
    } else if (a == L"--saver") {
      g.testSaver = true;
    } else if (a == L"--mem-low") {
      g.testMemLow = true;
    } else if (a == L"--hw-only") {
      g.testHw = true;
    } else if (a == L"--ahead" && i + 1 < argc) {
      g.testAhead = _wtoi(argv[++i]);
    } else if (a == L"--throttle" && i + 1 < argc) {
      g.testThrottle = _wtoi(argv[++i]);
    } else if (a == L"--yt-player" && i + 1 < argc) {
      g.testYouTubePlayer = _wtoi(argv[++i]);
    } else if (a == L"--browse-opt" && i + 1 < argc) {
      g.testBrowse = _wtoi(argv[++i]);
    } else if (a == L"--yt-home" && i + 1 < argc) {
      g.testYouTubeHome = _wtoi(argv[++i]);
    } else if (a == L"--max-height" && i + 1 < argc) {
      g.testMaxHeight = _wtoi(argv[++i]);
    } else if (a == L"--background") {
      g.testBackground = true;
    } else if (a == L"--page") {
      g.testPage = true;
    } else if (a == L"--profile") {
      g.testProfile = true;
    } else if (a == L"--strict") {
      g.testStrict = true;
    } else if (a == L"--hw-decode" && i + 1 < argc) {
      g.testHwDecode = _wtoi(argv[++i]);
    } else if (a == L"--media-buffer" && i + 1 < argc) {
      g.testMediaBuffer = _wtoi(argv[++i]);
    } else if (a == L"--trim" && i + 1 < argc) {
      g.testTrim = _wtoi(argv[++i]);
    } else if (a == L"--minutes" && i + 1 < argc) {
      g.testMinutes = _wtoi(argv[++i]);
    } else if (a == L"--vr-capture") {
      g.testVrCapture = true;
    } else if (a == L"--vr-away") {
      g.testVrAway = true;
    } else if (a == L"--with-discord") {
      g.testWithDiscord = true;
#endif
    } else if (!a.empty()) {
      if (!g.startUrl.empty()) g.startUrl += L' ';
      g.startUrl += a;  // several words = one search
    }
  }
  if (argv) LocalFree(argv);
  // One Discord window: a second --discord brings the first one to the front.
  if (g.discord && BringToFront(FindWindowW(kDiscordClass, nullptr))) return 0;

  // STA for WebView2; OLE for drag & drop of links and files.
  if (FAILED(OleInitialize(nullptr))) return 1;

  ConfigInit();
#ifdef FLOAT_SELFTEST
  if (!g.selftestDir.empty()) SelfTestConfig();
#endif
  if (!WindowCreate(nCmdShow)) {
    OleUninitialize();
    return 1;
  }
  BrowserInit();

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  OleUninitialize();
  return (int)msg.wParam;
}
