// Checks src/vr_pose.h: moving the VR window with the laser (grab, push, drop, save).
//   g++ -std=c++17 -Wall -Wextra -o vr-test tests/vr/test.cpp && ./vr-test
#include <cmath>
#include <cstdio>

#include "../../src/vr_pose.h"

using vrpose::Pose;

static int failures = 0;

static void Expect(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++failures;
}

static bool Near(const Pose& a, const Pose& b, float tol = 1e-4f) {
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 4; ++j)
      if (std::fabs(a.m[i][j] - b.m[i][j]) > tol) return false;
  return true;
}

static bool Near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }

// About Y (a turn of the head or the hand to the left for positive degrees), at a point.
static Pose Yaw(float deg, float x, float y, float z) {
  float r = deg * 3.14159265f / 180, c = std::cos(r), s = std::sin(r);
  return Pose{{{c, 0, s, x}, {0, 1, 0, y}, {-s, 0, c, z}}};
}

// About X (pitch), at the origin.
static Pose Pitch(float deg) {
  float r = deg * 3.14159265f / 180, c = std::cos(r), s = std::sin(r);
  return Pose{{{1, 0, 0, 0}, {0, c, -s, 0}, {0, s, c, 0}}};
}

static bool Rotation(const Pose& p) {
  for (int a = 0; a < 3; ++a)
    for (int b = 0; b < 3; ++b) {
      float dot = p.m[0][a] * p.m[0][b] + p.m[1][a] * p.m[1][b] + p.m[2][a] * p.m[2][b];
      if (!Near(dot, a == b ? 1.0f : 0.0f, 1e-4f)) return false;
    }
  return true;
}

int main() {
  // A controller, turned and tilted somewhere in the room; the window in front.
  Pose hand = vrpose::Mul(Yaw(30, 0.2f, 1.1f, -0.3f), Pitch(-20));
  Pose window = vrpose::At(0, 1.5f, -1.5f);

  Expect(Near(vrpose::Mul(vrpose::Inverse(hand), hand), vrpose::Identity()), "inverse of a rigid pose");
  Expect(Near(vrpose::Mul(hand, vrpose::Inverse(hand)), vrpose::Identity()), "... from both sides");

  // Grab: the window in the hand's frame. Not moved: dropped where it was.
  Pose held = vrpose::Mul(vrpose::Inverse(hand), window);
  Expect(Near(vrpose::Mul(hand, held), window), "grab and let go without moving: same place");

  // The hand moved 0.5 m to the right: so is the window.
  Pose moved = hand;
  moved.m[0][3] += 0.5f;
  Pose w2 = vrpose::Mul(moved, held);
  Expect(Near(w2.m[0][3], 0.5f) && Near(w2.m[1][3], 1.5f) && Near(w2.m[2][3], -1.5f), "hand moves right: window too");

  // The hand turned 90 degrees to the left where it is: the window swings round
  // it, from in front (-Z) to the left (-X), still facing the hand.
  Pose atHead = Yaw(0, 0, 1.5f, 0);
  Pose w3 = vrpose::Mul(Yaw(90, 0, 1.5f, 0), vrpose::Mul(vrpose::Inverse(atHead), window));
  Expect(Near(w3.m[0][3], -1.5f) && Near(w3.m[1][3], 1.5f) && Near(w3.m[2][3], 0), "turn left: window to the left");
  Expect(Near(w3.m[0][2], 1) && Near(w3.m[2][2], 0), "... its front toward the hand");

  // Let go: turned to face the head, level (no roll), wherever it was dropped.
  Pose rolled = vrpose::Mul(vrpose::At(0.3f, 1.2f, -1.0f), vrpose::Mul(Yaw(40, 0, 0, 0), Pitch(35)));
  Pose faced = vrpose::Facing(rolled, 0, 1.6f, 0);
  float fx = 0 - 0.3f, fy = 1.6f - 1.2f, fz = 0 - (-1.0f), fl = std::sqrt(fx * fx + fy * fy + fz * fz);
  Expect(Rotation(faced), "faced: still a rotation");
  Expect(Near(faced.m[0][2], fx / fl) && Near(faced.m[1][2], fy / fl) && Near(faced.m[2][2], fz / fl),
         "faced: front toward the head");
  Expect(Near(faced.m[1][0], 0), "faced: level (no roll)");
  Expect(faced.m[1][1] > 0, "faced: right way up");
  Expect(Near(faced.m[0][3], 0.3f) && Near(faced.m[1][3], 1.2f) && Near(faced.m[2][3], -1.0f), "faced: not moved");
  Pose ahead = vrpose::Facing(window, 0, 1.5f, 0);
  Expect(Near(ahead, window), "in front at eye height: as placed in front (no turn)");
  Expect(Near(vrpose::Facing(vrpose::At(0, 3, 0), 0, 1.6f, 0), vrpose::At(0, 3, 0)), "straight above the head: unchanged");
  Expect(Near(vrpose::Facing(window, 0, 1.5f, -1.5f), window), "head on it: unchanged");

  // The stick while holding it: farther, nearer, within limits.
  Pose r = vrpose::At(0, 0, -1);
  vrpose::Reach(&r, 1.5f, 0.3f, 10);
  Expect(Near(r.m[2][3], -1.5f) && Near(r.m[0][3], 0), "push: farther along the same line");
  vrpose::Reach(&r, 0.01f, 0.3f, 10);
  Expect(Near(r.m[2][3], -0.3f), "pull: not nearer than the limit");
  vrpose::Reach(&r, 1000, 0.3f, 10);
  Expect(Near(r.m[2][3], -10), "push: not farther than the limit");

  // Saved in the ini, read back.
  Pose back{};
  Expect(vrpose::FromText(vrpose::ToText(faced), &back) && Near(back, faced, 1e-3f), "ini: written and read back");
  Expect(vrpose::FromText(L"1 0 0 0.5  0 1 0 1.5  0 0 1 -2", &back) && Near(back, vrpose::At(0.5f, 1.5f, -2)),
         "ini: by hand, extra spaces");
  Expect(!vrpose::FromText(L"", &back), "ini: empty is no place");
  Expect(!vrpose::FromText(L"1 0 0 0 0 1 0 0 0 0 1", &back), "ini: 11 numbers");
  Expect(!vrpose::FromText(L"1 0 0 0 0 1 0 0 0 0 1 0 7", &back), "ini: 13 numbers");
  Expect(!vrpose::FromText(L"1 0 0 0 0 1 0 0 0 0 1 x", &back), "ini: not a number");
  Expect(!vrpose::FromText(L"2 0 0 0 0 1 0 0 0 0 1 0", &back), "ini: not a rotation (scaled)");
  Expect(!vrpose::FromText(L"1 1 0 0 0 1 0 0 0 0 1 0", &back), "ini: not a rotation (sheared)");
  Expect(!vrpose::FromText(L"1 0 0 30 0 1 0 0 0 0 1 0", &back), "ini: 30 m away");
  Expect(!vrpose::FromText(L"1 0 0 nan 0 1 0 0 0 0 1 0", &back), "ini: nan");

  // V-3c: a controller's laser on the window (0.8 x 0.45 m, 1.5 m in front, facing the user).
  const float w = 0.8f, h = 0.45f;
  float hx = 9, hy = 9;
  Expect(vrpose::Hit(window, w, h, vrpose::At(0, 1.5f, 0), 0.02f, 10, &hx, &hy) && Near(hx, 0) && Near(hy, 0),
         "laser: straight at the middle");
  Expect(vrpose::Hit(window, w, h, vrpose::At(0.3f, 1.6f, 0), 0.02f, 10, &hx, &hy) && Near(hx, 0.3f) && Near(hy, 0.1f),
         "laser: where on it");
  Expect(!vrpose::Hit(window, w, h, Yaw(180, 0, 1.5f, 0), 0.02f, 10), "laser: pointing away");
  Expect(!vrpose::Hit(window, w, h, vrpose::At(0.45f, 1.5f, 0), 0.02f, 10), "laser: past the edge");
  Expect(vrpose::Hit(window, w, h, vrpose::At(0.45f, 1.5f, 0), 0.10f, 10), "... within a wider margin");
  Expect(!vrpose::Hit(window, w, h, vrpose::At(0, 1.5f, 0), 0.02f, 1.0f), "laser: too far");
  Expect(!vrpose::Hit(window, w, h, vrpose::At(0, 1.5f, -2), 0.02f, 10), "laser: from behind, pointing away");
  Expect(vrpose::Hit(window, w, h, Yaw(180, 0, 1.5f, -3), 0.02f, 10), "laser: on its back");
  Expect(!vrpose::Hit(window, w, h, Yaw(30, 0.2f, 1.5f, 0), 0.02f, 10), "laser: turned 30 degrees, off it");
  Expect(vrpose::Hit(window, w, h, Yaw(10, 0.2f, 1.5f, 0), 0.02f, 10, &hx) && Near(hx, 0.2f - std::tan(0.17453f) * 1.5f, 1e-3f),
         "laser: turned 10 degrees, on it");
  Expect(!vrpose::Hit(window, w, h, Yaw(90, 0, 1.5f, -1.5f), 0.02f, 10), "laser: along its face");
  Pose side = Yaw(90, 1.5f, 1.5f, 0);  // to the right, turned
  Expect(vrpose::Hit(side, w, h, Yaw(-90, 0, 1.5f, 0), 0.02f, 10, &hx) && Near(hx, 0), "laser: a window to the side");

  // V-3c: the laser out for Float in the game.
  vrpose::Aim aim;
  Expect(!aim.Update(true, true, false, 1000), "aim: not at the first moment");
  Expect(!aim.Update(true, true, false, 1100), "aim: not before 150 ms");
  Expect(aim.Update(true, true, false, 1150), "aim: on after pointing 150 ms");
  Expect(aim.Update(true, false, false, 1400), "aim: kept a moment after");
  Expect(!aim.Update(true, false, false, 1550), "aim: off 400 ms after");
  Expect(!aim.Update(true, true, false, 2000) && !aim.Update(true, false, false, 2100) &&
             !aim.Update(true, true, false, 2200),
         "aim: a hand sweeping past does not");
  aim.Update(true, true, false, 2350);
  Expect(aim.on, "aim: on again");
  Expect(aim.Update(true, false, true, 3000), "aim: kept while busy (the trigger held)");
  Expect(!aim.Update(false, true, true, 3010), "aim: off at once with the dashboard open");
  Expect(!aim.Update(true, false, true, 3020), "aim: busy alone does not turn it on");

  // V-4: the window in sight of the head (its texture updated) or surely not.
  Pose head = vrpose::At(0, 1.5f, 0);  // looking down -Z, at the window
  Expect(vrpose::InView(head, window, w, h, 80), "view: straight at it");
  Expect(!vrpose::InView(Yaw(180, 0, 1.5f, 0), window, w, h, 80), "view: turned round");
  Expect(vrpose::InView(Yaw(90, 0, 1.5f, 0), window, w, h, 80), "view: turned 90 degrees, its edge in a wide view");
  Expect(!vrpose::InView(Yaw(90, 0, 1.5f, 0), window, w, h, 60), "... not in a narrow one");
  Expect(!vrpose::InView(Yaw(-100, 0, 1.5f, 0), window, w, h, 80), "view: turned 100 degrees right");
  Expect(vrpose::InView(vrpose::Mul(head, Pitch(-60)), window, w, h, 80), "view: looking down 60 degrees");
  Expect(vrpose::InView(vrpose::At(0.1f, 1.5f, -1.4f), window, w, h, 1), "view: head inside its sphere");
  Pose wrist = vrpose::At(0.25f, 0.8f, 0.05f);  // a hand hanging at the side, a small window on it
  Expect(!vrpose::InView(head, wrist, 0.15f, 0.08f, 80), "view: on a hand hanging down");
  Expect(vrpose::InView(vrpose::Mul(head, Pitch(-60)), wrist, 0.15f, 0.08f, 80), "... looked down at");
  Expect(vrpose::InView(head, vrpose::At(0.3f, 1.0f, -0.2f), 0.15f, 0.08f, 80), "view: on a hand raised in front");
  Expect(Near(vrpose::ViewCone(-1.39f, 1.25f, -1.47f, 1.46f, 0, 15), 78.7f, 0.2f), "view cone: a wide headset");
  Expect(Near(vrpose::ViewCone(-1.39f, 1.25f, -1.47f, 1.46f, -10, 15), 88.7f, 0.2f), "view cone: canted displays");
  Expect(vrpose::ViewCone(0, 0, 0, 0, 0, 15) == 90, "view cone: no projection");
  Expect(vrpose::ViewCone(-40, 40, -40, 40, 30, 15) == 120, "view cone: at most 120");

  // G-2: the page's pixels that VR shows. A headset drawing 2016 pixels over
  // tangents -1.39..1.24 (766 a tangent): 80 cm at 1.5 m needs 409 of a 1280 page.
  Expect(Near((float)vrpose::PictureScale(0.8, 1.5, 2016, -1.39, 1.24, 1, 1280, 1, 0.25), 0.375f, 1e-4f),
         "picture: 80 cm at 1.5 m, 409 of 1280 pixels -> 3/8");
  Expect(Near((float)vrpose::PictureScale(0.8, 1.5, 2016, -1.39, 1.24, 2, 1280, 1, 0.25), 0.75f, 1e-4f),
         "picture: twice the density -> 6/8");
  Expect(vrpose::PictureScale(0.8, 0.5, 2016, -1.39, 1.24, 1, 1280, 0.375, 0.25) == 1.0,
         "picture: walked up to it -> all of it at once");
  Expect(vrpose::PictureScale(0.24, 0.4, 2016, -1.39, 1.24, 1, 720, 1, 0.25) == 0.75,
         "picture: Discord on a hand, 460 of 720 -> 6/8");
  Expect(vrpose::PictureScale(0.1, 3, 2016, -1.39, 1.24, 1, 1280, 1, 0.25) == 0.25, "picture: far and small: lo");
  Expect(vrpose::PictureScale(0.1, 3, 2016, -1.39, 1.24, 1, 1280, 1, 0.5) == 0.5, "picture: lo for a small page");
  // From 4/8: 3.6/8 needed stays 4/8; 3.3/8 still 4/8 (not well below); 2.6/8 -> 3/8.
  auto from = [](double need) { return vrpose::PictureScale(need / 8, 1, 1000, -0.5, 0.5, 1, 1000, 0.5, 0.125); };
  Expect(from(3.6) == 0.5 && from(3.3) == 0.5 && from(2.6) == 0.375, "picture: smaller only when well below");
  Expect(from(4.2) == 0.625, "picture: larger at once");
  Expect(vrpose::PictureScale(0.8, 1.5, 0, 0, 0, 1, 1280, 0.625, 0.25) == 0.625, "picture: no headset: as now");

  // #7: the laser's click slop. Discord on a hand (26 cm, 728 CSS px): 1 cm, 28 px;
  // a window 80 cm wide 1.5 m away (480 px): 1 degree, 2.6 cm, 15.7 px.
  Expect(Near((float)vrpose::ClickSlop(0.26, 0.4, 728), 28.0f, 0.01f), "slop: on a hand, 1 cm");
  Expect(Near((float)vrpose::ClickSlop(0.8, 1.5, 480), 15.71f, 0.01f), "slop: in the room, 1 degree");
  Expect(vrpose::ClickSlop(0, 1, 480) == 0 && vrpose::ClickSlop(0.8, 1, 0) == 0, "slop: no window");
  {
    using P = vrpose::Press;
    P p;
    Expect(p.Moved(10, 10, 0) == P::kMove && !p.Dragging(), "press: moves go to the page with the trigger up");
    p.Start(100, 100, 1000, 20);
    Expect(p.Moved(160, 100, 1100) == P::kStill, "press: a jerk in the first 150 ms is not a drag");
    Expect(p.Moved(112, 110, 1300) == P::kStill, "press: within the slop, still a click");
    Expect(p.Moved(125, 100, 1400) == P::kDragStarts && p.Dragging(), "press: past the slop, a drag starts");
    Expect(p.Moved(101, 100, 1500) == P::kMove && p.Dragging(), "press: ... which goes on back inside it");
    p.End();
    Expect(!p.down && !p.drag, "press: let go");
    p.Start(100, 100, 1000, 20);
    Expect(!p.Long(1500), "long press: not before 600 ms");
    Expect(p.Moved(110, 100, 1550) == P::kStill && p.Long(1600) && p.held, "long press: held within the slop");
    Expect(!p.Long(1700), "long press: once");
    Expect(p.Moved(160, 100, 1800) == P::kMove && !p.Dragging(),
           "long press: moves after it go as they are, no press, no drag");
    p.Start(100, 100, 1000, 20);
    Expect(p.Moved(130, 100, 1200) == P::kDragStarts && !p.Long(2000), "long press: none after a drag began");
  }

  // V-3e: the window on a hand, looked at like a watch.
  float eye[3] = {0, 1.6f, 0};
  Pose wristUp = vrpose::Facing(vrpose::At(0.1f, 1.25f, -0.35f), eye[0], eye[1], eye[2]);  // raised, turned to the eyes
  // The head looking at it: its -Z toward the window (facing the point behind the head).
  auto lookAt = [&](const Pose& w) {
    return vrpose::Facing(vrpose::At(eye[0], eye[1], eye[2]), 2 * eye[0] - w.m[0][3], 2 * eye[1] - w.m[1][3],
                          2 * eye[2] - w.m[2][3]);
  };
  Pose glancing = lookAt(wristUp);
  Expect(vrpose::WristLook(glancing, wristUp, 45, 30, 0.8f), "wrist: raised, turned up and looked at");
  Expect(!vrpose::WristLook(glancing, vrpose::Mul(wristUp, Yaw(180, 0, 0, 0)), 45, 30, 0.8f), "wrist: turned away");
  Expect(!vrpose::WristLook(glancing, vrpose::Mul(wristUp, Yaw(60, 0, 0, 0)), 45, 30, 0.8f),
         "wrist: turned 60 degrees, not shown ...");
  Expect(vrpose::WristLook(glancing, vrpose::Mul(wristUp, Yaw(60, 0, 0, 0)), 65, 50, 1.0f), "... but kept shown");
  Pose ahead2 = vrpose::At(eye[0], eye[1], eye[2]);  // looking straight ahead: the hand ~43 degrees below
  Expect(!vrpose::WristLook(ahead2, wristUp, 45, 30, 0.8f), "wrist: not looked at (eyes ahead)");
  Expect(vrpose::WristLook(ahead2, wristUp, 65, 50, 1.0f), "... still within the wider gaze to keep it");
  Pose far = vrpose::Facing(vrpose::At(0.1f, 1.25f, -1.2f), eye[0], eye[1], eye[2]);
  Expect(!vrpose::WristLook(lookAt(far), far, 45, 30, 0.8f), "wrist: out of reach");
  Pose down = vrpose::Mul(vrpose::At(0.25f, 0.85f, 0.05f), Yaw(90, 0, 0, 0));  // hanging at the side, facing out
  Expect(!vrpose::WristLook(lookAt(down), down, 45, 30, 0.8f), "wrist: hanging down, even looked at");

  std::printf("%s (%d failed)\n", failures ? "FAILED" : "all passed", failures);
  return failures ? 1 : 0;
}
