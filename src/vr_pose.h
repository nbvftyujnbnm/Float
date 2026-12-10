// Rigid poses for the VR overlay (vr.cpp): rotation columns, then the position,
// laid out as OpenVR's HmdMatrix34_t (metres, SteamVR's standing space).
// Header-only and without OpenVR, so tests/vr/test.cpp checks it anywhere:
//   g++ -std=c++17 -Wall -Wextra -o vr-test tests/vr/test.cpp && ./vr-test
#pragma once

#include <cmath>
#include <cwchar>
#include <string>

namespace vrpose {

struct Pose {
  float m[3][4];
};

inline Pose Identity() {
  return Pose{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
}

inline Pose At(float x, float y, float z) {
  Pose p = Identity();
  p.m[0][3] = x;
  p.m[1][3] = y;
  p.m[2][3] = z;
  return p;
}

// a then b: b's frame given in a's (a controller's pose, then the window in it).
inline Pose Mul(const Pose& a, const Pose& b) {
  Pose r{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 4; ++j)
      r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0);
  return r;
}

// Of a rigid pose: the rotation transposed, the position turned back.
inline Pose Inverse(const Pose& a) {
  Pose r{};
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[j][i];
    r.m[i][3] = -(a.m[0][i] * a.m[0][3] + a.m[1][i] * a.m[1][3] + a.m[2][i] * a.m[2][3]);
  }
  return r;
}

// Turned to face a point (the head): +Z toward it (an overlay's front), +X level,
// so no roll. Unchanged where that has no answer: the point on it, or straight
// above or below it.
inline Pose Facing(const Pose& p, float hx, float hy, float hz) {
  float z[3] = {hx - p.m[0][3], hy - p.m[1][3], hz - p.m[2][3]};
  float zl = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
  if (zl < 1e-3f) return p;
  for (float& v : z) v /= zl;
  float x[3] = {z[2], 0, -z[0]};  // up x z
  float xl = std::sqrt(x[0] * x[0] + x[2] * x[2]);
  if (xl < 1e-3f) return p;
  x[0] /= xl;
  x[2] /= xl;
  float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};  // z x x
  Pose r = p;
  for (int i = 0; i < 3; ++i) {
    r.m[i][0] = x[i];
    r.m[i][1] = y[i];
    r.m[i][2] = z[i];
  }
  return r;
}

// Pushed away from (factor > 1) or pulled toward (< 1) the frame's origin, the
// distance kept within lo..hi metres: the window held at the end of the laser.
inline void Reach(Pose* p, float factor, float lo, float hi) {
  float d = std::sqrt(p->m[0][3] * p->m[0][3] + p->m[1][3] * p->m[1][3] + p->m[2][3] * p->m[2][3]);
  if (d < 1e-3f) return;
  float to = std::fmin(hi, std::fmax(lo, d * factor));
  for (int i = 0; i < 3; ++i) p->m[i][3] *= to / d;
}

// Where a laser meets an overlay: the ray from a pose's origin along its -Z (a
// controller's tip), the overlay a w x h metre rectangle centred on its pose, in
// its XY plane (either side). True if it meets it within margin metres of its
// edge and maxDist metres of the tip; *x, *y: where, in metres from its middle
// (+X right, +Y up).
inline bool Hit(const Pose& rect, float w, float h, const Pose& ray, float margin, float maxDist,
                float* x = nullptr, float* y = nullptr) {
  float dn = 0, cn = 0;
  for (int i = 0; i < 3; ++i) {
    dn += -ray.m[i][2] * rect.m[i][2];
    cn += (rect.m[i][3] - ray.m[i][3]) * rect.m[i][2];
  }
  if (std::fabs(dn) < 1e-4f) return false;  // along it
  float t = cn / dn;
  if (t <= 0 || t > maxDist) return false;  // behind the tip, or too far
  float lx = 0, ly = 0;
  for (int i = 0; i < 3; ++i) {
    float p = ray.m[i][3] - ray.m[i][2] * t - rect.m[i][3];
    lx += p * rect.m[i][0];
    ly += p * rect.m[i][1];
  }
  if (x) *x = lx;
  if (y) *y = ly;
  return std::fabs(lx) <= w / 2 + margin && std::fabs(ly) <= h / 2 + margin;
}

// V-4: whether a w x h metre rectangle centred on rect may be in sight of the
// head: some of it within halfAngle degrees of where the head looks (its -Z),
// taken round (its bounding sphere). False only when surely not: the head
// inside that sphere is in sight.
inline bool InView(const Pose& head, const Pose& rect, float w, float h, float halfAngle) {
  float d2 = 0, along = 0;
  for (int i = 0; i < 3; ++i) {
    float v = rect.m[i][3] - head.m[i][3];
    d2 += v * v;
    along += -head.m[i][2] * v;
  }
  float d = std::sqrt(d2), r = 0.5f * std::sqrt(w * w + h * h);
  if (d <= r) return true;
  const float deg = 180 / 3.14159265f;
  float off = std::acos(std::fmax(-1.0f, std::fmin(1.0f, along / d))) * deg;  // the middle from straight ahead
  return off - std::asin(r / d) * deg < halfAngle;
}

// V-3e: a glance at a watch. A window on a hand is looked at like one when its
// front (+Z) turns to the head within facing degrees, its middle is within gaze
// degrees of where the head looks (-Z), and it is within reach metres.
inline bool WristLook(const Pose& head, const Pose& win, float facing, float gaze, float reach) {
  float d2 = 0, front = 0, ahead = 0;
  for (int i = 0; i < 3; ++i) {
    float v = head.m[i][3] - win.m[i][3];  // from the window to the head
    d2 += v * v;
    front += win.m[i][2] * v;
    ahead += head.m[i][2] * v;  // -Z of the head . (window - head)
  }
  float d = std::sqrt(d2);
  if (d > reach) return false;
  if (d < 1e-3f) return true;
  const float deg = 180 / 3.14159265f;
  auto angle = [&](float dot) { return std::acos(std::fmax(-1.0f, std::fmin(1.0f, dot / d))) * deg; };
  return angle(front) < facing && angle(ahead) < gaze;
}

// V-4: the half angle (degrees) of a cone round where the head looks that holds
// what an eye sees: its projection's tangents (GetProjectionRaw: left, right,
// top, bottom), its turn from the head's forward (canted displays), and a
// margin. 90 when the tangents make no sense.
inline float ViewCone(float l, float r, float t, float b, float eyeTurn, float margin) {
  float x = std::fmax(std::fabs(l), std::fabs(r)), y = std::fmax(std::fabs(t), std::fabs(b));
  if (!(x > 0.1f && x < 50 && y > 0.1f && y < 50)) return 90;
  return std::fmin(120.0f, std::atan(std::sqrt(x * x + y * y)) * 180 / 3.14159265f + std::fabs(eyeTurn) + margin);
}

// G-2: the share of the page's pixels (on the desktop: pageW wide) that VR can
// show. A window w metres wide d metres from the eyes spans w / d of the eye's
// tangents (GetProjectionRaw's r - l), which the game draws in rw pixels
// (SteamVR's recommended size, its supersampling in it): that many pixels,
// times density (1: as many as the game's own). In eighths, rounded up (never
// fewer pixels than that), from lo to 1. Smaller than now only once it is well
// below (an eighth and a quarter), so that a head moving a little does not
// draw the page again and again. now when the headset tells nothing.
inline double PictureScale(double w, double d, double rw, double l, double r, double density, double pageW,
                           double now, double lo) {
  if (!(w > 0 && rw > 0 && r - l > 0.1 && r - l < 100 && density > 0 && pageW > 0)) return now;
  lo = std::fmin(1.0, std::fmax(0.125, lo));
  double need = w / std::fmax(d, 0.2) * rw / (r - l) * density / pageW;
  double k = std::fmin(1.0, std::fmax(lo, std::ceil(need * 8 - 1e-6) / 8));
  if (k < now && need > now - 1.25 / 8) return now;
  return k;
}

// #7: a laser click on the page stays a click although the hands shake. With
// the trigger held, the press is kept where it was pulled until it is known
// what it is: a click (let go within slop CSS px of there), a drag (moved
// further, once the first `still` ms are over: pulling the trigger jerks the
// hand) or, #8, a long press (held within the slop for `hold` ms: a right
// click there, as a phone's long press). ClickSlop: about 1 degree as seen
// from distM metres away, at least 1 cm on a window widthM metres wide that
// shows pageCss CSS px across.
inline double ClickSlop(double widthM, double distM, double pageCss) {
  if (!(widthM > 0 && pageCss > 0)) return 0;
  return std::fmax(0.01, distM * 0.017455) / widthM * pageCss;
}

struct Press {
  bool down = false, drag = false, held = false;  // the trigger held; a drag; a long press (done)
  float x = 0, y = 0;             // where the trigger was pulled (CSS px)
  unsigned long long at = 0;      // ... and when (ms)
  double slop = 0;
  void Start(float px, float py, unsigned long long now, double s) {
    down = true;
    drag = held = false;
    x = px;
    y = py;
    at = now;
    slop = s;
  }
  // The laser moved to px,py: kStill while it is still a click (nothing to the
  // page); kDragStarts when it becomes a drag (the press at x,y, then the
  // move); kMove for a move as it is (the drag on; no press: the trigger up,
  // or a long press done, buttons up).
  enum Step { kStill, kMove, kDragStarts };
  Step Moved(float px, float py, unsigned long long now, unsigned still = 150) {
    if (!down || held || drag) return kMove;
    if (now - at < still || std::hypot(px - x, py - y) <= slop) return kStill;
    drag = true;
    return kDragStarts;
  }
  // Held still for hold ms: true once, when it becomes a long press.
  bool Long(unsigned long long now, unsigned hold = 600) {
    if (!down || drag || held || now - at < hold) return false;
    return held = true;
  }
  bool Dragging() const { return down && drag; }
  void End() { down = drag = held = false; }
};

// V-3c: whether SteamVR's laser is out for Float while the dashboard is closed
// (the game gets no controller input while it is). On once a controller has
// pointed at the window for dwell ms (not as a hand sweeps past), kept while it
// points or the laser is busy with it (on it, the trigger held, the window held,
// the keyboard open), off linger ms after that. Off at once when it can't be
// (the dashboard open, or turned off).
struct Aim {
  bool on = false;
  unsigned long long from = 0, last = 0;  // pointing since; last pointed or busy
  bool Update(bool can, bool pointed, bool busy, unsigned long long now, unsigned dwell = 150,
              unsigned linger = 400) {
    if (!pointed) from = 0;
    else if (!from) from = now;
    if (!can) {
      on = false;
    } else if (on) {
      if (pointed || busy) last = now;
      on = now - last < linger;
    } else if (pointed && now - from >= dwell) {
      on = true;
      last = now;
    }
    return on;
  }
};

// For the ini (VrPlace): the 12 numbers, row by row.
inline std::wstring ToText(const Pose& p) {
  std::wstring s;
  wchar_t b[32];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 4; ++j) {
      std::swprintf(b, 32, L"%s%.4f", s.empty() ? L"" : L" ", (double)p.m[i][j]);
      s += b;
    }
  return s;
}

// From the ini: false unless 12 numbers, a rotation (unit columns at right angles)
// and within 20 m of the room's middle.
inline bool FromText(const std::wstring& s, Pose* out) {
  Pose p{};
  const wchar_t* c = s.c_str();
  for (int k = 0; k < 12; ++k) {
    wchar_t* end = nullptr;
    float v = std::wcstof(c, &end);
    if (end == c || !std::isfinite(v)) return false;
    p.m[k / 4][k % 4] = v;
    c = end;
  }
  while (*c == L' ' || *c == L'\t') ++c;
  if (*c) return false;
  for (int a = 0; a < 3; ++a)
    for (int b = a; b < 3; ++b) {
      float dot = p.m[0][a] * p.m[0][b] + p.m[1][a] * p.m[1][b] + p.m[2][a] * p.m[2][b];
      if (std::fabs(dot - (a == b ? 1.0f : 0.0f)) > 0.01f) return false;
    }
  float d2 = p.m[0][3] * p.m[0][3] + p.m[1][3] * p.m[1][3] + p.m[2][3] * p.m[2][3];
  if (d2 > 20.0f * 20.0f) return false;
  *out = p;
  return true;
}

}  // namespace vrpose
