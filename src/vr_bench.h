// G-0: what Float costs a VR game, measured on the user's PC. Pure functions
// here (tests/vrbench); the measuring is in vr.cpp (SteamVR's frame timing) and
// gpustats.cpp (Windows' GPU counters for Float's processes).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <string>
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
  int samples = 0;
};

// Frames and GPU use while Float was shown, or hidden and stopped.
struct Phase {
  std::vector<Frame> frames;
  GpuUse gpu;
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
// "ゲームの GPU +0.42 ms・合成 +0.11 ms・VRAM 214 MB".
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
  return s + b;
}

}  // namespace vrbench
