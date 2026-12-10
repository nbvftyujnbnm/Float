// Checks src/vr_bench.h: the numbers of the VR load measurement (G-0).
//   g++ -std=c++17 -Wall -Wextra -o vrbench-test tests/vrbench/test.cpp && ./vrbench-test
#include <cmath>
#include <cstdio>

#include "../../src/vr_bench.h"

using namespace vrbench;

static int failures = 0;

static void Expect(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++failures;
}

static bool Near(double a, double b) { return std::fabs(a - b) < 1e-4; }

static Frame F(uint32_t i, float game, float comp, bool dropped = false, bool reproj = false) {
  Frame f;
  f.index = i;
  f.gameGpuMs = game;
  f.compositorGpuMs = comp;
  f.totalGpuMs = game + comp;
  f.dropped = dropped;
  f.reprojected = reproj;
  return f;
}

int main() {
  // Median and 95th percentile.
  Expect(SpreadOf({}).median == 0 && SpreadOf({}).p95 == 0, "no values: zeros");
  Expect(SpreadOf({3}).median == 3 && SpreadOf({3}).p95 == 3, "one value");
  Expect(Near(SpreadOf({4, 1, 3, 2}).median, 2.5), "even count: the middle two averaged");
  Expect(SpreadOf({5, 1, 3}).median == 3, "odd count: the middle one");
  std::vector<float> hundred;
  for (int i = 1; i <= 100; ++i) hundred.push_back((float)i);
  Expect(SpreadOf(hundred).p95 == 95, "p95 of 1..100 is 95");
  std::vector<float> twenty;
  for (int i = 1; i <= 20; ++i) twenty.push_back((float)i);
  Expect(SpreadOf(twenty).p95 == 19, "p95 of 1..20 is 19 (nearest rank)");

  // Frames are read overlapping: each frame once.
  Phase p;
  p.Add(F(10, 5, 1));
  p.Add(F(11, 6, 1, true));
  p.Add(F(10, 5, 1));
  p.Add(F(12, 7, 2, false, true));
  Expect(p.frames.size() == 3, "a frame read twice counts once");
  Expect(p.Game().median == 6 && p.Compositor().median == 1, "game and compositor medians");
  Expect(p.Total().median == 7, "total median");
  Expect(p.Dropped() == 1 && p.Reprojected() == 1, "dropped and reprojected frames");

  // GPU counters: instance names.
  std::wstring eng = L"pid_1234_luid_0x00000000_0x0000D1A5_phys_0_eng_3_engtype_VideoDecode";
  Expect(PidOf(eng) == 1234, "pid from an engine instance");
  Expect(EngineOf(eng) == L"VideoDecode", "engine type");
  Expect(PidOf(L"pid_77_luid_0x00000000_0x0000D1A5_phys_0") == 77 && EngineOf(L"pid_77_luid_0x0_phys_0").empty(),
         "memory instance: pid, no engine");
  Expect(PidOf(L"_Total") == 0 && PidOf(L"luid_0x0") == 0, "no pid");
  GpuUse g;
  AddEngine(&g, L"3D", 2);
  AddEngine(&g, L"3D", 1.5);
  AddEngine(&g, L"Copy", 0.5);
  AddEngine(&g, L"VideoDecode", 4);
  AddEngine(&g, L"Compute_0", 1);
  Expect(Near(g.engine3d, 3.5) && Near(g.copy, 0.5) && Near(g.videoDecode, 4) && Near(g.other, 1),
         "engines into their buckets");

  // Averages over a phase, and the summary line.
  Phase shown, hidden;
  GpuUse a, b;
  a.engine3d = 4;
  a.dedicatedMB = 200;
  b.engine3d = 2;
  b.dedicatedMB = 220;
  shown.AddGpu(a);
  shown.AddGpu(b);
  Expect(Near(shown.MeanGpu().engine3d, 3) && Near(shown.MeanGpu().dedicatedMB, 210) && shown.MeanGpu().samples == 2,
         "GPU use averaged");
  for (uint32_t i = 0; i < 9; ++i) {
    shown.Add(F(i, 6.5f, 1.25f));
    hidden.Add(F(100 + i, 6.0f, 1.0f));
  }
  std::wstring line = Summary(shown, hidden);
  Expect(line == L"ゲームの GPU +0.50 ms・合成 +0.25 ms・VRAM 210 MB", "summary line");
  Expect(Signed(-0.123f) == L"-0.12 ms", "negative difference");
  // Without SteamVR's timings, or without the counters: said, not shown as zero.
  Expect(Summary(shown, Phase{}) == L"SteamVR のフレーム時間なし・VRAM 210 MB", "summary without timings");
  Expect(Summary(hidden, shown) == L"ゲームの GPU -0.50 ms・合成 -0.25 ms・VRAM 不明", "summary without counters");

  std::printf("%d failed\n", failures);
  return failures ? 1 : 0;
}
