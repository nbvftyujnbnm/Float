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

  // #13 P0: both windows' processes, each once (a PID with its creation time).
  auto P = [](uint32_t pid, uint64_t born, int kind, bool read = true, uint64_t wsMB = 10, uint64_t cpu = 0,
              uint64_t faults = 0) {
    Proc p;
    p.pid = pid;
    p.born = born;
    p.kind = kind;
    p.read = read;
    p.ws = wsMB << 20;
    p.privateWs = (wsMB / 2) << 20;
    p.commit = (wsMB * 2) << 20;
    p.cpu = cpu;
    p.faults = faults;
    return p;
  };
  std::vector<Proc> set;
  Expect(AddProc(&set, P(100, 1, kHostMain)) && AddProc(&set, P(200, 2, kHostDiscord)), "two hosts");
  Expect(AddProc(&set, P(300, 3, kBrowser)) && AddProc(&set, P(301, 4, kRenderer)), "the browser's processes");
  Expect(!AddProc(&set, P(300, 3, kOther)) && set[2].kind == kBrowser, "found again by the tree walk: once, its kind kept");
  Expect(AddProc(&set, P(400, 5, kOther)) && !AddProc(&set, P(400, 5, kGpuProcess)) && set[4].kind == kGpuProcess,
         "found first as other, then known: the known kind");
  Expect(AddProc(&set, P(301, 9, kRenderer)), "a reused PID (another creation time) is another process");
  Expect(!AddProc(&set, P(0, 0, kOther)), "no PID: not added");
  Expect(AddProc(&set, P(500, 0, kUtility, false)), "one that cannot be read is in the set");
  Total t = TotalOf(set);
  Expect(t.processes == 7 && t.unread == 1, "counted: 7, one unread");
  Expect(t.ws == (60ull << 20) && t.privateWs == (30ull << 20) && t.commit == (120ull << 20),
         "sums of the read ones only (unread: unknown, not zero)");
  Expect(t.kinds[kHostMain] == 1 && t.kinds[kHostDiscord] == 1 && t.kinds[kBrowser] == 1 && t.kinds[kRenderer] == 2 &&
             t.kinds[kGpuProcess] == 1 && t.kinds[kUtility] == 1,
         "kinds counted");
  Expect(std::string(KindName(kGpuProcess)) == "gpu" && KindNameW(kHostDiscord) == L"host-discord" &&
             std::string(KindName(99)) == "other",
         "kind names");

  // CPU and page faults between two samples, of the processes in both.
  std::vector<Proc> before{P(1, 1, kHostMain, true, 10, 1000000, 100), P(2, 2, kRenderer, true, 10, 0, 0),
                      P(3, 3, kGpuProcess, true, 10, 500000, 10)};
  std::vector<Proc> after{P(1, 1, kHostMain, true, 10, 3000000, 300), P(2, 7, kRenderer, true, 10, 9000000, 900),
                      P(3, 3, kGpuProcess, false), P(4, 4, kUtility, true, 10, 5000000, 50)};
  Rates r = RatesBetween(before, after, 1000);
  // Only PID 1 is in both and read both times: 0.2 s of CPU in 1 s, 200 faults.
  Expect(r.processes == 1 && Near(r.cpuPercent, 20) && Near(r.faultsPerSecond, 200),
         "rates: a reused PID, an unread one and a new one left out");
  Expect(RatesBetween(before, before, 0).processes == 0, "no time: no rates");
  MemUse m;
  m.Add(TotalOf(before));
  m.Add(TotalOf(after));
  m.Add(r);
  Expect(m.Samples() == 2 && m.processes == 4 && m.unread == 1 && m.kinds[kUtility] == 1 && m.cpuPercent.size() == 1,
         "memory samples of a phase");
  Expect(Near(SpreadOf(m.wsMB).median, 30), "working set in MB");

  // The capture's counts, a second.
  CaptureUse c;
  c.arrived = 90;
  c.copied = 30;
  c.ms = 3000;
  Expect(Near(c.PerSecond(c.arrived), 30) && Near(c.PerSecond(c.copied), 10) && CaptureUse{}.PerSecond(5) == 0,
         "per second");

  // The page's video (float.js "vstats:").
  VideoRead vr;
  Expect(ParseVideo(L"12.50,300,2,854,480,0", &vr) && Near(vr.t, 12.5) && vr.frames == 300 && vr.dropped == 2 &&
             vr.width == 854 && vr.height == 480 && !vr.paused,
         "a reading");
  Expect(ParseVideo(L"0.00,0,0,0,0,1", &vr) && vr.paused, "paused");
  Expect(!ParseVideo(L"12.5,300,2,854,480", &vr) && !ParseVideo(L"12.5,300,2,854,480,0,1", &vr) &&
             !ParseVideo(L"12.5,-3,2,854,480,0", &vr) && !ParseVideo(L"1e9,3,2,854,480,0", &vr) &&
             !ParseVideo(L"12.5,,2,854,480,0", &vr) && !ParseVideo(L"", &vr),
         "anything else is refused");
  auto Vr = [](double t, uint64_t frames, uint64_t dropped, uint64_t at) {
    VideoRead r;
    r.t = t;
    r.frames = frames;
    r.dropped = dropped;
    r.width = 854;
    r.height = 480;
    r.at = at;
    return r;
  };
  VideoUse v;
  v.Read(Vr(10, 300, 1, 1000));
  v.Read(Vr(10.1, 303, 1, 1100));  // another frame's answer in the same round: left out
  v.Read(Vr(11, 330, 1, 2000));
  v.Read(Vr(12, 360, 3, 3000));
  v.Close();
  Expect(v.reads == 3 && Near(v.playedS, 2) && Near(v.wallS, 2) && v.frames == 60 && v.dropped == 2 && v.width == 854,
         "a phase: played 2 s in 2 s, 60 frames, 2 dropped");
  v.Read(Vr(50, 900, 0, 10000));
  v.Read(Vr(51, 930, 0, 11000));
  v.Read(Vr(0.5, 10, 0, 12000));  // another video: what came before counts, a new stretch
  v.Read(Vr(1.5, 40, 0, 13000));
  v.Close();
  Expect(Near(v.playedS, 4) && Near(v.wallS, 4) && v.frames == 120, "a second phase, with another video in it");
  VideoUse once;
  once.Read(Vr(5, 100, 0, 1000));
  once.Close();
  Expect(once.reads == 1 && once.wallS == 0, "one reading: no stretch");

  // The card: the working set of all of Float's processes, when measured.
  shown.mem.Add(TotalOf(before));
  Expect(Summary(shown, hidden) == L"ゲームの GPU +0.50 ms・合成 +0.25 ms・VRAM 210 MB・メモリ 30 MB", "summary with memory");

  // #13 P2: the frames' changed parts: clamped to the frame, overlaps once.
  Expect(AreaInside({}, 100, 100) == 0, "no dirty regions: nothing changed");
  Expect(AreaInside({{0, 0, 100, 100}}, 100, 100) == 10000, "the whole frame");
  Expect(AreaInside({{-10, -10, 30, 30}}, 100, 100) == 400, "clamped to the frame");
  Expect(AreaInside({{0, 0, 10, 10}, {5, 5, 10, 10}}, 100, 100) == 175, "an overlap counted once");
  Expect(AreaInside({{0, 0, 10, 10}, {20, 0, 10, 10}, {0, 0, 10, 10}}, 100, 100) == 200, "apart, and the same twice");
  Expect(AreaInside({{90, 90, 50, 50}, {200, 0, 5, 5}, {0, 0, 0, 5}}, 100, 100) == 100, "outside and empty ones");
  CaptureUse cu;
  Expect(cu.DirtyShare() < 0, "no frames told: no share (null)");
  cu.dirtyArea = 2500;
  cu.frameArea = 10000;
  Expect(Near(cu.DirtyShare(), 0.25), "a quarter changed");
  GpuUse g1, g2;
  g1.dedicatedMB = 100;
  g1.hostDedicatedMB = 10;
  g2.dedicatedMB = 120;
  g2.hostDedicatedMB = 14;
  Phase hp;
  hp.AddGpu(g1);
  hp.AddGpu(g2);
  Expect(Near(hp.MeanGpu().dedicatedMB, 110) && Near(hp.MeanGpu().hostDedicatedMB, 12), "Float's own VRAM averaged");

  std::printf("%d failed\n", failures);
  return failures ? 1 : 0;
}
