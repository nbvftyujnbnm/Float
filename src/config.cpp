// Float.ini handling. The file is UTF-16LE with BOM so that the
// GetPrivateProfile* APIs read and write Unicode (Japanese site names etc).
//
// Location (FloatVR.exe: FloatVR in place of Float, its own settings and data):
//   portable : <exe folder>\Float.ini exists -> data in <exe folder>\Float.data
//   default  : %LOCALAPPDATA%\Float\Float.ini, data in %LOCALAPPDATA%\Float\WebView2
#include "app.h"

static const wchar_t kSec[] = L"Float";
// The Discord window keeps its own place, look and VR place in [Discord]; the
// rest (lightness, VR behaviour, BlockAds...) is shared from [Float].
static const wchar_t* Own() { return g.discord ? L"Discord" : kSec; }

static bool FileExists(const std::wstring& p) {
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// A new or empty settings file gets the UTF-16LE BOM (an empty Float.ini made
// by hand for the portable mode too, #12); without it the profile APIs write ANSI.
void EnsureUnicodeIni(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  LARGE_INTEGER size{};
  if (GetFileSizeEx(f, &size) && size.QuadPart == 0) {
    const unsigned char bom[2] = {0xFF, 0xFE};
    DWORD w = 0;
    WriteFile(f, bom, 2, &w, nullptr);
  }
  CloseHandle(f);
}

static int ReadInt(const wchar_t* key, int def, const wchar_t* sec = kSec) {
  return (int)GetPrivateProfileIntW(sec, key, def, g.iniPath.c_str());
}
static std::wstring ReadStr(const wchar_t* key, const std::wstring& def, const wchar_t* sec = kSec) {
  std::wstring buf(4096, L'\0');
  DWORD n = GetPrivateProfileStringW(sec, key, def.c_str(), &buf[0], (DWORD)buf.size(),
                                     g.iniPath.c_str());
  buf.resize(n);
  return buf;
}
static void WriteInt(const wchar_t* key, int v, const wchar_t* sec = kSec) {
  WritePrivateProfileStringW(sec, key, std::to_wstring(v).c_str(), g.iniPath.c_str());
}
static void WriteStr(const wchar_t* key, const std::wstring& v, const wchar_t* sec = kSec) {
  WritePrivateProfileStringW(sec, key, v.c_str(), g.iniPath.c_str());
}
static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void LoadSites() {
  std::wstring buf(32768, L'\0');
  DWORD n = GetPrivateProfileSectionW(L"Sites", &buf[0], (DWORD)buf.size(), g.iniPath.c_str());
  if (n == 0) {
    // First run: write the default list so that it can be edited.
    static const wchar_t kDefaults[] =
        L"YouTube=https://www.youtube.com/\0"
        L"Twitch=https://www.twitch.tv/\0"
        L"ニコニコ動画=https://www.nicovideo.jp/\0"
        L"ABEMA=https://abema.tv/\0"
        L"TVer=https://tver.jp/\0"
        L"Vimeo=https://vimeo.com/\0";
    WritePrivateProfileSectionW(L"Sites", kDefaults, g.iniPath.c_str());
    buf.assign(kDefaults, sizeof(kDefaults) / sizeof(wchar_t));
    n = (DWORD)buf.size() - 1;
  }
  g.cfg.sites.clear();
  for (const wchar_t* p = buf.c_str(); *p && p < buf.c_str() + n; p += wcslen(p) + 1) {
    std::wstring line(p);
    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) continue;
    std::wstring name = Trim(line.substr(0, eq)), url = Trim(line.substr(eq + 1));
    if (!name.empty() && !url.empty() && g.cfg.sites.size() < 100)
      g.cfg.sites.emplace_back(name, url);
  }
}

void ConfigInit() {
  std::wstring dir = ExeDir(), name = kAppName;
  std::wstring portable = dir + L"\\" + name + L".ini";
  if (FileExists(portable)) {
    g.iniPath = portable;
    g.dataDir = dir + L"\\" + name + L".data";
  } else {
    wchar_t lad[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", lad, MAX_PATH);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(lad) + L"\\" + name : dir + L"\\" + name + L".data";
    CreateDirectoryW(base.c_str(), nullptr);
    g.iniPath = base + L"\\" + name + L".ini";
    g.dataDir = base + L"\\WebView2";
  }
  EnsureUnicodeIni(g.iniPath);

  Config& c = g.cfg;
  if (g.discord) {  // its own defaults: a tall window, not locked to 16:9, on the left hand in VR
    c.aspectLock = false;
    c.vrAttach = 1;
    c.vrHandWidth = 26;
  }
  c.x = ReadInt(L"X", 0, Own());
  c.y = ReadInt(L"Y", 0, Own());
  c.w = ReadInt(L"Width", 0, Own());
  c.h = ReadInt(L"Height", 0, Own());
  c.topmost = ReadInt(L"Topmost", 1, Own()) != 0;
  c.opacity = Clamp(ReadInt(L"Opacity", 100, Own()), 20, 100);
  c.aspectLock = ReadInt(L"AspectLock", c.aspectLock, Own()) != 0;
  c.restoreLastUrl = ReadInt(L"RestoreLastUrl", 1) != 0;
  c.fullscreenToMonitor = ReadInt(L"FullscreenToMonitor", 0) != 0;
  c.devTools = ReadInt(L"DevTools", 0) != 0;
  c.frame = Clamp(ReadInt(L"FrameWidth", 4), 0, 16);
  c.homeUrl = Trim(ReadStr(L"HomeUrl", L""));
  c.lastUrl = Trim(ReadStr(L"LastUrl", L"", Own()));
  c.searchUrl = Trim(ReadStr(L"SearchUrl", c.searchUrl));
  c.memorySaver = ReadInt(L"MemorySaver", c.memorySaver) != 0;
  c.trimInFit = ReadInt(L"TrimInFit", c.trimInFit) != 0;
  c.throttleInFit = ReadInt(L"ThrottleInFit", c.throttleInFit) != 0;
  c.trimInBackground = ReadInt(L"TrimInBackground", c.trimInBackground) != 0;
  c.trimAfterLoad = ReadInt(L"TrimAfterLoad", c.trimAfterLoad) != 0;
  c.youtubePlayer = ReadInt(L"YouTubePlayer", c.youtubePlayer) != 0;
  c.youtubeHome = ReadInt(L"YouTubeHome", c.youtubeHome) != 0;
  c.homeSites = lstrcmpiW(Trim(ReadStr(L"StartPage", L"youtube")).c_str(), L"sites") == 0;
  c.youtubeClean = ReadInt(L"YouTubeClean", c.youtubeClean) != 0;
  c.blockAds = ReadInt(L"BlockAds", c.blockAds) != 0;
  c.hwDecodeOnly = ReadInt(L"HardwareDecodeOnly", c.hwDecodeOnly) != 0;
  c.strictTracking = ReadInt(L"StrictTracking", c.strictTracking) != 0;
  c.bufferAhead = Clamp(ReadInt(L"BufferAhead", c.bufferAhead), 0, 3600);
  c.mediaBufferMb = Clamp(ReadInt(L"MediaBufferMB", c.mediaBufferMb), 0, 1024);
  c.vrOverlay = ReadInt(L"VrOverlay", c.vrOverlay, Own()) != 0;
  c.vrWidth = Clamp(ReadInt(L"VrWidth", c.vrWidth, Own()), 10, 1000);
  c.vrDistance = Clamp(ReadInt(L"VrDistance", c.vrDistance, Own()), 30, 1000);
  c.vrAttach = Clamp(ReadInt(L"VrAttach", c.vrAttach, Own()), 0, 2);
  c.vrHandWidth = Clamp(ReadInt(L"VrHandWidth", c.vrHandWidth, Own()), 5, 100);
  c.vrPlace = Trim(ReadStr(L"VrPlace", L"", Own()));
  c.vrInGame = ReadInt(L"VrInGame", c.vrInGame) != 0;
  c.vrGlance = ReadInt(L"VrGlance", c.vrGlance) != 0;
  c.vrJapanese = ReadInt(L"VrJapanese", c.vrJapanese) != 0;
  c.vrYieldGpu = ReadInt(L"VrYieldGpu", c.vrYieldGpu) != 0;
  // #13 P2: the Discord window may have its own ([Discord] VrMaxFps=15: text needs fewer pictures).
  c.vrMaxFps = Clamp(ReadInt(L"VrMaxFps", c.vrMaxFps), 0, 240);
  c.vrMaxFps = Clamp(ReadInt(L"VrMaxFps", c.vrMaxFps, Own()), 0, 240);
  c.vrRestAway = ReadInt(L"VrRestAway", c.vrRestAway) != 0;
  c.vrPixelDensity = Clamp(ReadInt(L"VrPixelDensity", c.vrPixelDensity), 0, 400);
  c.vrPixelDensity = Clamp(ReadInt(L"VrPixelDensity", c.vrPixelDensity, Own()), 0, 400);
  c.maxVideoHeight = Clamp(ReadInt(L"MaxVideoHeight", c.maxVideoHeight), 0, 4320);
  c.updateCheck = ReadInt(L"UpdateCheck", c.updateCheck) != 0;
  c.updateNotified = Trim(ReadStr(L"UpdateNotified", L""));
  c.browserArgs = Trim(ReadStr(L"BrowserArguments", L""));
  LoadSites();
  if (kVrEdition) {  // FloatVR (G-1): in VR from the start; none of the PiP window's settings
    c.vrOverlay = true;
    c.topmost = false;
    c.fullscreenToMonitor = false;
  }

  // Make the keys visible in the file for people who edit it by hand.
  if (GetPrivateProfileIntW(kSec, L"FrameWidth", -1, g.iniPath.c_str()) == (UINT)-1) {
    WriteInt(L"FrameWidth", c.frame);
    WriteStr(L"HomeUrl", c.homeUrl);
    WriteStr(L"SearchUrl", c.searchUrl);
    WriteInt(L"RestoreLastUrl", c.restoreLastUrl);
    if (!kVrEdition) WriteInt(L"FullscreenToMonitor", c.fullscreenToMonitor);
    WriteStr(L"BrowserArguments", c.browserArgs);
    WriteInt(L"DevTools", c.devTools);
  }
  if (GetPrivateProfileIntW(kSec, L"MemorySaver", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"MemorySaver", c.memorySaver);
  if (GetPrivateProfileIntW(kSec, L"TrimInFit", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"TrimInFit", c.trimInFit);
  if (GetPrivateProfileIntW(kSec, L"ThrottleInFit", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"ThrottleInFit", c.throttleInFit);
  if (GetPrivateProfileIntW(kSec, L"TrimInBackground", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"TrimInBackground", c.trimInBackground);
  if (GetPrivateProfileIntW(kSec, L"TrimAfterLoad", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"TrimAfterLoad", c.trimAfterLoad);
  if (GetPrivateProfileIntW(kSec, L"YouTubePlayer", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"YouTubePlayer", c.youtubePlayer);
  if (GetPrivateProfileIntW(kSec, L"YouTubeHome", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"YouTubeHome", c.youtubeHome);
  if (GetPrivateProfileIntW(kSec, L"YouTubeClean", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"YouTubeClean", c.youtubeClean);
  if (GetPrivateProfileIntW(kSec, L"BlockAds", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"BlockAds", c.blockAds);
  if (GetPrivateProfileIntW(kSec, L"HardwareDecodeOnly", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"HardwareDecodeOnly", c.hwDecodeOnly);
  if (GetPrivateProfileIntW(kSec, L"BufferAhead", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"BufferAhead", c.bufferAhead);
  if (GetPrivateProfileIntW(kSec, L"MediaBufferMB", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"MediaBufferMB", c.mediaBufferMb);
  if (GetPrivateProfileIntW(kSec, L"VrWidth", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrWidth", c.vrWidth);
  if (GetPrivateProfileIntW(kSec, L"VrDistance", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrDistance", c.vrDistance);
  if (GetPrivateProfileIntW(kSec, L"VrHandWidth", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrHandWidth", c.vrHandWidth);
  if (GetPrivateProfileIntW(kSec, L"VrInGame", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrInGame", c.vrInGame);
  if (GetPrivateProfileIntW(kSec, L"VrGlance", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrGlance", c.vrGlance);
  if (GetPrivateProfileIntW(kSec, L"VrJapanese", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrJapanese", c.vrJapanese);
  if (kVrEdition && GetPrivateProfileIntW(kSec, L"VrYieldGpu", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrYieldGpu", c.vrYieldGpu);
  if (kVrEdition && GetPrivateProfileIntW(kSec, L"VrMaxFps", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrMaxFps", c.vrMaxFps);
  if (kVrEdition && GetPrivateProfileIntW(kSec, L"VrRestAway", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrRestAway", c.vrRestAway);
  if (kVrEdition && GetPrivateProfileIntW(kSec, L"VrPixelDensity", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"VrPixelDensity", c.vrPixelDensity);
  if (GetPrivateProfileIntW(kSec, L"MaxVideoHeight", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"MaxVideoHeight", c.maxVideoHeight);
  if (GetPrivateProfileIntW(kSec, L"StrictTracking", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"StrictTracking", c.strictTracking);
  if (GetPrivateProfileIntW(kSec, L"UpdateCheck", -1, g.iniPath.c_str()) == (UINT)-1)
    WriteInt(L"UpdateCheck", c.updateCheck);
}

int g_configSaves = 0;
int ConfigSaves() { return g_configSaves; }

void ConfigSave() {
  ++g_configSaves;
#ifdef FLOAT_SELFTEST
  if (!g.selftestDir.empty()) return;  // never touch the user's settings in tests
#endif
  RECT r = g.fullscreen ? g.restoreRect : g.normalRect;
  Config& c = g.cfg;
  const wchar_t* own = Own();
  if (r.right > r.left && r.bottom > r.top) {
    WriteInt(L"X", r.left, own);
    WriteInt(L"Y", r.top, own);
    WriteInt(L"Width", r.right - r.left, own);
    WriteInt(L"Height", r.bottom - r.top, own);
  }
  if (!kVrEdition) WriteInt(L"Topmost", c.topmost, own);
  WriteInt(L"Opacity", c.opacity, own);
  WriteInt(L"AspectLock", c.aspectLock, own);
  if (c.restoreLastUrl) WriteStr(L"LastUrl", c.lastUrl, own);
  if (!kVrEdition) WriteInt(L"VrOverlay", c.vrOverlay, own);
  WriteInt(L"VrWidth", c.vrWidth, own);  // the VR toolbar's smaller / larger
  WriteInt(L"VrHandWidth", c.vrHandWidth, own);
  WriteInt(L"VrAttach", c.vrAttach, own);  // ... and its hand button
  WriteStr(L"VrPlace", c.vrPlace, own);    // ... and where it was moved to
  if (g.discord) return;  // the rest is the main window's
  if (!kVrEdition) WriteInt(L"FullscreenToMonitor", c.fullscreenToMonitor);
  WriteStr(L"StartPage", c.homeSites ? L"sites" : L"youtube");  // the menu's "sites as home"
  if (!c.updateNotified.empty()) WriteStr(L"UpdateNotified", c.updateNotified);
}
