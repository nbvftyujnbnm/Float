// G-0: what Float costs a VR game, measured on the user's PC. Pure functions
// here (tests/vrbench); the measuring is in vr.cpp (SteamVR's frame timing) and
// gpustats.cpp (Windows' GPU counters for Float's processes).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

namespace vrbench {

// One frame as SteamVR's compositor timed it (Compositor_FrameTiming).
struct Frame {
  uint32_t index = 0;
  float gameGpuMs = 0;        // the game's rendering (m_flPreSubmitGpuMs)
  float compositorGpuMs = 0;  // SteamVR's: distortion, overlays (m_flCompositorRenderGpuMs)
  float totalGpuMs = 0;       // both, from vsync (m_flTotalRenderGpuMs)
  bool dropped = false;       // the previous frame was shown again (m_nNumDroppedFrames)
  bool reprojected = false;   // reprojected for CPU or GPU time (m_nReprojectionFlags & 3)
};

struct Spread {
  float median = 0, p95 = 0;
};

// The median and the 95th percentile (nearest rank) of some values.
inline Spread SpreadOf(std::vector<float> v) {
  Spread s;
  if (v.empty()) return s;
  std::sort(v.begin(), v.end());
  s.median = v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
  size_t rank = (v.size() * 95 + 99) / 100;  // ceil(0.95 n), 1-based
  s.p95 = v[std::max<size_t>(rank, 1) - 1];
  return s;
}

// GPU use of Float's processes (Windows' "GPU Engine" and "GPU Process Memory"
// counters, as Task Manager shows them), averaged over a phase.
struct GpuUse {
  double engine3d = 0, copy = 0, videoDecode = 0, other = 0;  // % busy, summed over the processes
  double dedicatedMB = 0, sharedMB = 0;                        // memory on the GPU, and shared with it
  double hostDedicatedMB = 0, hostSharedMB = 0;                // ... of those Float's own (the capture's device; #13 P2)
  int samples = 0;
};

// ---- #13 P0: the memory and CPU of all of Float's processes ----
//
// Float's two windows (main and Discord) share one WebView2 browser: its
// browser, GPU and utility processes and both windows' renderers belong to
// both. The set is the union of the two hosts and the browser's processes,
// each counted once. A PID alone does not name a process (Windows reuses it):
// with its creation time it does.

enum Kind { kHostMain, kHostDiscord, kBrowser, kRenderer, kGpuProcess, kUtility, kOther, kKinds };

inline const char* KindName(int k) {
  static const char* const names[kKinds] = {"host-main", "host-discord", "browser", "renderer",
                                            "gpu", "utility", "other"};
  return k >= 0 && k < kKinds ? names[k] : "other";
}

inline std::wstring KindNameW(int k) {
  std::wstring w;
  for (const char* c = KindName(k); *c; ++c) w += (wchar_t)*c;
  return w;
}

// One of Float's processes at one moment.
struct Proc {
  uint32_t pid = 0;
  uint64_t born = 0;          // creation time (FILETIME): a reused PID is another process
  int kind = kOther;
  bool read = false;          // its counters could be read (else unknown, not zero)
  uint64_t ws = 0, privateWs = 0, commit = 0;  // bytes: working set, its private part, private commit
  uint64_t faults = 0;        // page faults since it started
  uint64_t cpu = 0;           // kernel + user time, 100 ns
};

inline bool Same(const Proc& a, const Proc& b) { return a.pid == b.pid && a.born == b.born; }

// Adds a process unless it is in already. Found again with a known kind, an
// "other" takes that kind (the browser's list knows more than the tree walk).
inline bool AddProc(std::vector<Proc>* set, const Proc& p) {
  if (!p.pid) return false;
  for (Proc& o : *set) {
    if (!Same(o, p)) continue;
    if (o.kind == kOther) o.kind = p.kind;
    if (!o.read && p.read) {
      int kind = o.kind;
      o = p;
      o.kind = kind;
    }
    return false;
  }
  set->push_back(p);
  return true;
}

// All of them at one moment: sums of what could be read.
struct Total {
  uint64_t ws = 0, privateWs = 0, commit = 0, faults = 0, cpu = 0;
  int processes = 0, unread = 0;
  int kinds[kKinds] = {};
};

inline Total TotalOf(const std::vector<Proc>& set) {
  Total t;
  for (const Proc& p : set) {
    ++t.processes;
    ++t.kinds[p.kind >= 0 && p.kind < kKinds ? p.kind : kOther];
    if (!p.read) {
      ++t.unread;
      continue;
    }
    t.ws += p.ws;
    t.privateWs += p.privateWs;
    t.commit += p.commit;
    t.faults += p.faults;
    t.cpu += p.cpu;
  }
  return t;
}

// From one sample to the next, `ms` later: CPU in % of one core and page
// faults a second, of the processes read in both (one that started or ended
// in between is left out: its share of the time is not known).
struct Rates {
  double cpuPercent = 0, faultsPerSecond = 0;
  int processes = 0;
};

inline Rates RatesBetween(const std::vector<Proc>& before, const std::vector<Proc>& after, uint64_t ms) {
  Rates r;
  if (!ms) return r;
  uint64_t cpu = 0, faults = 0;
  for (const Proc& b : after) {
    if (!b.read) continue;
    for (const Proc& a : before) {
      if (!Same(a, b) || !a.read || b.cpu < a.cpu || b.faults < a.faults) continue;
      cpu += b.cpu - a.cpu;
      faults += b.faults - a.faults;
      ++r.processes;
      break;
    }
  }
  r.cpuPercent = cpu / 10000.0 / (double)ms * 100.0;
  r.faultsPerSecond = faults * 1000.0 / (double)ms;
  return r;
}

// Each second of a phase: what all of Float's processes held and used.
struct MemUse {
  std::vector<float> wsMB, privateWsMB, commitMB, cpuPercent, faultsPerSecond;
  int processes = 0, unread = 0;  // the most seen in one sample
  int kinds[kKinds] = {};         // ... in the sample with the most processes

  void Add(const Total& t) {
    const double mb = 1024.0 * 1024.0;
    wsMB.push_back((float)(t.ws / mb));
    privateWsMB.push_back((float)(t.privateWs / mb));
    commitMB.push_back((float)(t.commit / mb));
    if (t.processes > processes)
      for (int k = 0; k < kKinds; ++k) kinds[k] = t.kinds[k];
    processes = std::max(processes, t.processes);
    unread = std::max(unread, t.unread);
  }
  void Add(const Rates& r) {
    cpuPercent.push_back((float)r.cpuPercent);
    faultsPerSecond.push_back((float)r.faultsPerSecond);
  }
  int Samples() const { return (int)wsMB.size(); }
};

// What the window capture did in a phase (Windows.Graphics.Capture's frames,
// the copies of them, the textures given to SteamVR), and for each phase of
// this kind how long after it began the first new picture came (-1: none).
struct CaptureUse {
  uint64_t arrived = 0, copied = 0, sent = 0, ms = 0;
  std::vector<long> firstPictureMs;
  // #13 P2: the frames' changed parts (Windows 11 24H2's dirty regions), summed
  // over the frames that came, and the frames' areas: what a copy of only the
  // changed parts would copy. 0 frame area: not reported.
  uint64_t dirtyArea = 0, frameArea = 0;
  double PerSecond(uint64_t n) const { return ms ? n * 1000.0 / (double)ms : 0; }
  double DirtyShare() const { return frameArea ? (double)dirtyArea / (double)frameArea : -1; }
};

// #13 P2: the area of rectangles (x, y, w, h) inside a w x h frame, each clamped
// to it, overlaps counted once (a sweep over the rectangles' rows).
struct Rect { int32_t x, y, w, h; };
inline uint64_t AreaInside(const std::vector<Rect>& rects, int32_t fw, int32_t fh) {
  std::vector<Rect> r;
  for (Rect a : rects) {
    int32_t x0 = std::max<int32_t>(0, a.x), y0 = std::max<int32_t>(0, a.y);
    int32_t x1 = std::min<int32_t>(fw, a.x + a.w), y1 = std::min<int32_t>(fh, a.y + a.h);
    if (x1 > x0 && y1 > y0) r.push_back({x0, y0, x1 - x0, y1 - y0});
  }
  if (r.empty()) return 0;
  std::vector<int32_t> ys;
  for (const Rect& a : r) {
    ys.push_back(a.y);
    ys.push_back(a.y + a.h);
  }
  std::sort(ys.begin(), ys.end());
  ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
  uint64_t area = 0;
  for (size_t i = 0; i + 1 < ys.size(); ++i) {  // each band of rows: the union of its spans
    std::vector<std::pair<int32_t, int32_t>> spans;
    for (const Rect& a : r)
      if (a.y <= ys[i] && a.y + a.h >= ys[i + 1]) spans.push_back({a.x, a.x + a.w});
    std::sort(spans.begin(), spans.end());
    int64_t width = 0, end = INT32_MIN;
    for (const auto& sp : spans) {
      if (sp.second <= end) continue;
      width += sp.second - std::max<int64_t>(sp.first, end);
      end = sp.second;
    }
    area += (uint64_t)width * (uint64_t)(ys[i + 1] - ys[i]);
  }
  return area;
}

// One reading of the page's video (float.js "vstats:", from whichever frame
// has it: "seconds,frames,dropped,width,height,paused"), and when it came (ms).
struct VideoRead {
  double t = 0;
  uint64_t frames = 0, dropped = 0;
  int width = 0, height = 0;
  bool paused = false;
  uint64_t at = 0;
};

// Numbers only, all six; false for anything else (a frame may send it).
inline bool ParseVideo(const std::wstring& s, VideoRead* r) {
  double v[6];
  size_t at = 0;
  for (int i = 0; i < 6; ++i) {
    size_t end = s.find(L',', at);
    if ((end == std::wstring::npos) != (i == 5)) return false;
    std::wstring part = s.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at);
    if (part.empty() || part.size() > 14 || part.find_first_not_of(L"0123456789.") != std::wstring::npos) return false;
    wchar_t* stop = nullptr;
    v[i] = std::wcstod(part.c_str(), &stop);
    if (!stop || *stop) return false;
    at = end + 1;
  }
  r->t = v[0];
  r->frames = (uint64_t)v[1];
  r->dropped = (uint64_t)v[2];
  r->width = (int)v[3];
  r->height = (int)v[4];
  r->paused = v[5] != 0;
  return true;
}

// The page's video over the phases of a kind: from each one's first reading
// to its last, the seconds it played and the frames it showed against the
// time between. Another video (fewer frames, or back in time) starts a new
// stretch; the stretch before it counts.
struct VideoUse {
  double playedS = 0, wallS = 0;
  uint64_t frames = 0, dropped = 0;
  int width = 0, height = 0, reads = 0;

  void Read(const VideoRead& r) {
    if (has_ && r.at < last_.at + 300) return;  // one a second: a second frame's answer is left out
    if (has_ && (r.frames < last_.frames || r.t + 0.5 < last_.t)) Close();
    if (!has_) first_ = r;
    has_ = true;
    last_ = r;
    width = r.width;
    height = r.height;
    ++reads;
  }
  void Close() {  // the phase is over
    if (has_ && last_.at > first_.at) {
      playedS += std::max(0.0, last_.t - first_.t);
      wallS += (last_.at - first_.at) / 1000.0;
      frames += last_.frames - first_.frames;
      dropped += last_.dropped >= first_.dropped ? last_.dropped - first_.dropped : 0;
    }
    has_ = false;
  }

 private:
  bool has_ = false;
  VideoRead first_, last_;
};

// Frames and use while Float was shown, out of sight or hidden.
struct Phase {
  std::vector<Frame> frames;
  GpuUse gpu;
  MemUse mem;
  CaptureUse capture;
  VideoUse video;
  void Add(const Frame& f) {
    for (const Frame& o : frames)
      if (o.index == f.index) return;  // timings are read overlapping
    frames.push_back(f);
  }
  void AddGpu(const GpuUse& g) {
    gpu.engine3d += g.engine3d;
    gpu.copy += g.copy;
    gpu.videoDecode += g.videoDecode;
    gpu.other += g.other;
    gpu.dedicatedMB += g.dedicatedMB;
    gpu.sharedMB += g.sharedMB;
    gpu.hostDedicatedMB += g.hostDedicatedMB;
    gpu.hostSharedMB += g.hostSharedMB;
    ++gpu.samples;
  }
  GpuUse MeanGpu() const {
    GpuUse m = gpu;
    if (gpu.samples) {
      double n = gpu.samples;
      m.engine3d /= n;
      m.copy /= n;
      m.videoDecode /= n;
      m.other /= n;
      m.dedicatedMB /= n;
      m.sharedMB /= n;
      m.hostDedicatedMB /= n;
      m.hostSharedMB /= n;
    }
    return m;
  }
  Spread Game() const { return Of(&Frame::gameGpuMs); }
  Spread Compositor() const { return Of(&Frame::compositorGpuMs); }
  Spread Total() const { return Of(&Frame::totalGpuMs); }
  int Dropped() const { return (int)std::count_if(frames.begin(), frames.end(), [](const Frame& f) { return f.dropped; }); }
  int Reprojected() const {
    return (int)std::count_if(frames.begin(), frames.end(), [](const Frame& f) { return f.reprojected; });
  }

 private:
  Spread Of(float Frame::*m) const {
    std::vector<float> v;
    v.reserve(frames.size());
    for (const Frame& f : frames) v.push_back(f.*m);
    return SpreadOf(v);
  }
};

// A counter instance of "GPU Engine" or "GPU Process Memory":
// "pid_1234_luid_0x00000000_0x0000D1A5_phys_0_eng_3_engtype_VideoDecode".
// The process id (0 if none) and the engine type ("" for memory).
inline uint32_t PidOf(const std::wstring& instance) {
  if (instance.compare(0, 4, L"pid_") != 0) return 0;
  uint32_t pid = 0;
  for (size_t i = 4; i < instance.size() && instance[i] >= L'0' && instance[i] <= L'9'; ++i)
    pid = pid * 10 + (uint32_t)(instance[i] - L'0');
  return pid;
}

inline std::wstring EngineOf(const std::wstring& instance) {
  size_t at = instance.find(L"_engtype_");
  return at == std::wstring::npos ? L"" : instance.substr(at + 9);
}

// Adds one engine instance's busy % to the right bucket.
inline void AddEngine(GpuUse* g, const std::wstring& engine, double percent) {
  if (engine == L"3D") g->engine3d += percent;
  else if (engine == L"Copy") g->copy += percent;
  else if (engine == L"VideoDecode") g->videoDecode += percent;
  else g->other += percent;
}

// What Float adds (shown minus hidden), as one line for the VR card:
// "ゲームの GPU +0.42 ms・合成 +0.11 ms・VRAM 214 MB・メモリ 180 MB".
inline std::wstring Signed(float ms) {
  wchar_t b[32];
  std::swprintf(b, 32, L"%+.2f ms", ms);
  return b;
}

inline std::wstring Summary(const Phase& shown, const Phase& hidden) {
  std::wstring s;
  if (shown.frames.empty() || hidden.frames.empty()) {
    s = L"SteamVR のフレーム時間なし";
  } else {
    s = L"ゲームの GPU " + Signed(shown.Game().median - hidden.Game().median) + L"・合成 " +
        Signed(shown.Compositor().median - hidden.Compositor().median);
  }
  GpuUse u = shown.MeanGpu();
  wchar_t b[48];
  if (u.samples) std::swprintf(b, 48, L"・VRAM %.0f MB", u.dedicatedMB);
  else std::swprintf(b, 48, L"・VRAM 不明");
  s += b;
  // #13: the working set of all of Float's processes (both windows), shown.
  if (shown.mem.Samples()) {
    std::swprintf(b, 48, L"・メモリ %.0f MB", SpreadOf(shown.mem.wsMB).median);
    s += b;
  }
  return s;
}

}  // namespace vrbench
