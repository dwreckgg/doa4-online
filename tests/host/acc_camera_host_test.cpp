// Host tests for doa4_acc_camera.h (P2 sagittal-plane mirror + FEET camera framing + LH/RH LookAt invariants).
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../../src/doa4_acc_camera.h"

namespace {

using namespace doa4::acc_camera;

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
  }
}

#define CK(expr) Check((expr), #expr, __LINE__)

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

Matrix MakePerspectiveLH(float fovy_rad, float aspect, float zn, float zf) {
  const float ys = 1.0f / std::tan(0.5f * fovy_rad);
  const float xs = ys / aspect;
  const float q = zf / (zf - zn);
  return {xs, 0, 0, 0, 0, ys, 0, 0, 0, 0, q, 1.0f, 0, 0, -zn * q, 0};
}

Matrix MakeLookAtLH(const Vec3& eye, const Vec3& aim) {
  Vec3 f{};
  Normalize(Sub(aim, eye), &f);
  Vec3 r{};
  Normalize(Cross({0.0f, 1.0f, 0.0f}, f), &r);
  Vec3 u = Cross(f, r);
  return {r[0], u[0], f[0], 0.0f, r[1], u[1], f[1], 0.0f, r[2], u[2], f[2], 0.0f,
          -Dot(eye, r), -Dot(eye, u), -Dot(eye, f), 1.0f};
}

Matrix MakeLookAtRH(const Vec3& eye, const Vec3& aim) {
  Vec3 dir{};
  Normalize(Sub(aim, eye), &dir);
  const Vec3 f = Scale(dir, -1.0f);
  Vec3 r{};
  Normalize(Cross(dir, {0.0f, 1.0f, 0.0f}), &r);
  Vec3 u = Cross(r, dir);
  return {r[0], u[0], f[0], 0.0f, r[1], u[1], f[1], 0.0f, r[2], u[2], f[2], 0.0f,
          -Dot(eye, r), -Dot(eye, u), -Dot(eye, f), 1.0f};
}

void TestInvertAndLookAtConventions() {
  const Vec3 eye{0.35f, 1.50f, -1.10f};
  const Vec3 aim{0.05f, 1.48f, 0.02f};
  const Matrix proj = MakePerspectiveLH(0.62f, 16.0f / 9.0f, 0.1f, 50.0f);

  // LH round-trip
  {
    const Matrix v = MakeLookAtLH(eye, aim);
    Matrix inv{};
    CK(InvertAffineView(v, &inv));
    const Matrix id = Mul4x4(v, inv);
    for (int i = 0; i < 16; ++i) CK(Near(id[i], (i % 5 == 0) ? 1.0f : 0.0f));
    Matrix rebuilt{};
    CK(BuildLookAtMatchingConvention(eye, aim, v, eye, aim, &rebuilt));
    for (int i = 0; i < 16; ++i) CK(Near(rebuilt[i], v[i]));
    const Matrix vp = Mul4x4(v, proj);
    const Matrix rec_proj = Mul4x4(inv, vp);
    for (int i = 0; i < 16; ++i) CK(Near(rec_proj[i], proj[i]));
  }

  // RH round-trip
  {
    const Matrix v = MakeLookAtRH(eye, aim);
    Matrix inv{};
    CK(InvertAffineView(v, &inv));
    Matrix rebuilt{};
    CK(BuildLookAtMatchingConvention(eye, aim, v, eye, aim, &rebuilt));
    for (int i = 0; i < 16; ++i) CK(Near(rebuilt[i], v[i]));
  }
}

void TestP1EyesNoOpAndHeadFraming() {
  const Vec3 head{0.0f, 1.50f, 0.0f};
  const Vec3 init_eye{0.30f, 1.50f, -1.00f};
  const Vec3 init_aim{-0.06f, 1.48f, 0.00f};
  const Matrix proj = MakePerspectiveLH(0.265f, 16.0f / 9.0f, 0.1f, 50.0f);  // telephoto portrait lens
  const Matrix init_view = MakeLookAtLH(init_eye, init_aim);
  const Matrix init_vp = Mul4x4(init_view, proj);

  SkeletonFrame skel{};
  skel.head_pos = head;
  skel.eye0_pos = {-0.03f, 1.52f, -0.08f};
  skel.eye1_pos = {0.03f, 1.52f, -0.08f};
  skel.ankle_r_pos = {-0.10f, 0.10f, 0.0f};
  skel.ankle_l_pos = {0.10f, 0.10f, 0.0f};

  // P1 EYES stays untouched (no-op).
  {
    Vec3 eye = init_eye, aim = init_aim;
    Matrix view = init_view, vp = init_vp;
    CK(!AdjustSelectCamera(/*active_row=*/1, /*is_p2_side=*/false, skel, eye, aim, view, vp));
    CK(eye == init_eye && aim == init_aim && view == init_view && vp == init_vp);
  }

  // HeadUsesLeftSide flags Lei Fang (12) and Lisa (15) only; Christie (20) wears ornaments on her right (-X) side.
  CK(HeadUsesLeftSide(12u) && HeadUsesLeftSide(15u));
  for (uint8_t ch : {uint8_t(1), uint8_t(5), uint8_t(7), uint8_t(10), uint8_t(13), uint8_t(20), uint8_t(21)}) {
    CK(!HeadUsesLeftSide(ch));
  }

  // P1 HEAD (right-side girl, e.g. Hitomi/Christie): stays on +X side, lifts aim for tiara headroom, pulls back.
  {
    Vec3 eye = init_eye, aim = init_aim;
    Matrix view = init_view, vp = init_vp;
    CK(AdjustSelectCamera(/*active_row=*/0, /*is_p2_side=*/false, skel, eye, aim, view, vp, /*head_left_side=*/false));
    CK(eye[0] > head[0]);  // stays on same side as init_eye (+0.30)
    CK(aim[1] >= head[1] + kHeadAimAboveBoneM - 1e-4f);
    CK(aim[1] > init_aim[1] + 0.02f);
    const float d0 = std::sqrt(Dot(Sub(init_eye, init_aim), Sub(init_eye, init_aim)));
    const float d1 = std::sqrt(Dot(Sub(eye, aim), Sub(eye, aim)));
    CK(d1 >= d0 * kHeadMinPullbackScale - 1e-4f && d1 <= kHeadMaxDistanceM + 1e-4f);
    const Matrix expected_vp = Mul4x4(view, proj);
    for (int i = 0; i < 16; ++i) CK(Near(vp[i], expected_vp[i]));
  }

  // P1 HEAD (left-side girl: Lei Fang / Lisa): mirrors to opposite side (-X) AND lifts/pulls back.
  {
    Vec3 eye = init_eye, aim = init_aim;
    Matrix view = init_view, vp = init_vp;
    CK(AdjustSelectCamera(/*active_row=*/0, /*is_p2_side=*/false, skel, eye, aim, view, vp, /*head_left_side=*/true));
    CK(eye[0] < head[0]);  // mirrored to left-ear side
    CK(aim[1] >= head[1] + kHeadAimAboveBoneM - 1e-4f);
    const float d0 = std::sqrt(Dot(Sub(init_eye, init_aim), Sub(init_eye, init_aim)));
    const float d1 = std::sqrt(Dot(Sub(eye, aim), Sub(eye, aim)));
    CK(d1 >= d0 * kHeadMinPullbackScale - 1e-4f && d1 <= kHeadMaxDistanceM + 1e-4f);
  }

  // P2 HEAD (left-side girl: Lei Fang / Lisa): does NOT mirror (P2 already faces left ear), lifts/pulls back.
  {
    const Vec3 p2_eye{-0.30f, 1.50f, -1.00f};
    const Vec3 p2_aim{+0.06f, 1.48f, 0.00f};
    const Matrix p2_view = MakeLookAtLH(p2_eye, p2_aim);
    const Matrix p2_vp = Mul4x4(p2_view, proj);
    Vec3 eye = p2_eye, aim = p2_aim;
    Matrix view = p2_view, vp = p2_vp;
    CK(AdjustSelectCamera(/*active_row=*/0, /*is_p2_side=*/true, skel, eye, aim, view, vp, /*head_left_side=*/true));
    CK(eye[0] < head[0]);  // stays on P2's natural left-ear side
    CK(aim[1] >= head[1] + kHeadAimAboveBoneM - 1e-4f);
  }

  // P2 HEAD (right-side girl: Christie): DOES mirror to +X so her right-side (-X) bow is in view.
  {
    const Vec3 p2_eye{-0.30f, 1.50f, -1.00f};
    const Vec3 p2_aim{+0.06f, 1.48f, 0.00f};
    const Matrix p2_view = MakeLookAtLH(p2_eye, p2_aim);
    const Matrix p2_vp = Mul4x4(p2_view, proj);
    Vec3 eye = p2_eye, aim = p2_aim;
    Matrix view = p2_view, vp = p2_vp;
    CK(AdjustSelectCamera(/*active_row=*/0, /*is_p2_side=*/true, skel, eye, aim, view, vp,
                          /*head_left_side=*/HeadUsesLeftSide(20u)));
    CK(eye[0] > head[0]);  // mirrored to show right-ear ornament
    CK(aim[1] >= head[1] + kHeadAimAboveBoneM - 1e-4f);
  }
}

void TestP2MirrorPreservesDistanceAndSwapsSide() {
  // Girl at origin facing -Z (eyes along X axis): camera at front-left (-X, -Z) -> should reflect to front-right (+X, -Z).
  const Vec3 head{1.0f, 1.50f, 2.0f};
  SkeletonFrame skel{};
  skel.head_pos = head;
  skel.eye0_pos = {head[0] - 0.03f, head[1] + 0.02f, head[2] - 0.08f};
  skel.eye1_pos = {head[0] + 0.03f, head[1] + 0.02f, head[2] - 0.08f};
  skel.ankle_r_pos = {head[0] - 0.10f, 0.10f, head[2]};
  skel.ankle_l_pos = {head[0] + 0.10f, 0.10f, head[2]};

  const Vec3 init_eye{head[0] - 0.40f, 1.52f, head[2] - 0.90f};
  const Vec3 init_aim{head[0] + 0.05f, 1.50f, head[2]};
  const Matrix proj = MakePerspectiveLH(0.62f, 16.0f / 9.0f, 0.1f, 50.0f);
  const Matrix init_view = MakeLookAtLH(init_eye, init_aim);
  const Matrix init_vp = Mul4x4(init_view, proj);

  // EYES (active_row == 1) on P2: pure sagittal-plane mirror preserving exact distance & height.
  Vec3 eye = init_eye, aim = init_aim;
  Matrix view = init_view, vp = init_vp;
  CK(AdjustSelectCamera(/*active_row=*/1, /*is_p2_side=*/true, skel, eye, aim, view, vp));

  // X offset relative to head flipped from -0.40 to +0.40; Y and Z preserved.
  CK(Near(eye[0] - head[0], +0.40f));
  CK(Near(eye[1], init_eye[1]));
  CK(Near(eye[2] - head[2], -0.90f));
  // Distance preserved.
  const Vec3 d0 = Sub(init_eye, head);
  const Vec3 d1 = Sub(eye, head);
  CK(Near(Dot(d0, d0), Dot(d1, d1)));
  // Involution: sign-invariant in eye0/eye1 swap.
  SkeletonFrame skel_swapped = skel;
  std::swap(skel_swapped.eye0_pos, skel_swapped.eye1_pos);
  Vec3 eye2 = init_eye, aim2 = init_aim;
  Matrix view2 = init_view, vp2 = init_vp;
  CK(AdjustSelectCamera(1, true, skel_swapped, eye2, aim2, view2, vp2));
  for (int i = 0; i < 3; ++i) {
    CK(Near(eye2[i], eye[i]));
    CK(Near(aim2[i], aim[i]));
  }
  // ViewProj equals rebuilt view * proj.
  const Matrix expected_vp = Mul4x4(view, proj);
  for (int i = 0; i < 16; ++i) CK(Near(vp[i], expected_vp[i]));
}

void TestFeetFramingAndBoundsGuard() {
  const Vec3 head{0.0f, 1.55f, 0.0f};
  SkeletonFrame skel{};
  skel.head_pos = head;
  skel.eye0_pos = {-0.03f, 1.57f, -0.08f};
  skel.eye1_pos = {0.03f, 1.57f, -0.08f};
  skel.ankle_r_pos = {-0.12f, 0.12f, 0.04f};
  skel.ankle_l_pos = {0.10f, 0.10f, -0.02f};

  const Vec3 init_eye{0.30f, 1.52f, -0.95f};
  const Vec3 init_aim{0.0f, 1.52f, 0.0f};
  // Test both wide (35 deg) and portrait telephoto (~15 deg, matching DOA4 Character Select) projections.
  for (float fovy : {0.62f, 0.265f}) {
    const Matrix proj = MakePerspectiveLH(fovy, 16.0f / 9.0f, 0.1f, 50.0f);
    const Matrix init_view = MakeLookAtLH(init_eye, init_aim);
    const Matrix init_vp = Mul4x4(init_view, proj);

    for (bool p2 : {false, true}) {
      Vec3 eye = init_eye, aim = init_aim;
      Matrix view = init_view, vp = init_vp;
      CK(AdjustSelectCamera(/*active_row=*/2, p2, skel, eye, aim, view, vp));
      const Vec3 mid = Scale(Add(skel.ankle_r_pos, skel.ankle_l_pos), 0.5f);
      CK(Near(aim[0], mid[0]));
      CK(Near(aim[1], mid[1] - kFeetAimDropM));
      CK(Near(aim[2], mid[2]));
      const float hdist = std::hypot(eye[0] - mid[0], eye[2] - mid[2]);
      CK(hdist >= kFeetMinDistanceM - 1e-4f && hdist <= kFeetMaxDistanceM + 1e-4f);
      if (fovy < 0.30f) {
        // Telephoto portrait lens must pull back past 2.0 m so both sandals fit comfortably in frame.
        CK(hdist > 2.0f && hdist < 2.6f);
      }
      CK(Near(eye[1], mid[1] + hdist * kFeetHeightRatio));
      const Matrix expected_vp = Mul4x4(view, proj);
      for (int i = 0; i < 16; ++i) CK(Near(vp[i], expected_vp[i]));
    }
  }

  // Uninitialized (zero) ankles -> refused cleanly without modifying camera.
  const Matrix proj = MakePerspectiveLH(0.62f, 16.0f / 9.0f, 0.1f, 50.0f);
  const Matrix init_view = MakeLookAtLH(init_eye, init_aim);
  const Matrix init_vp = Mul4x4(init_view, proj);
  SkeletonFrame bad_skel = skel;
  bad_skel.ankle_r_pos = {0.0f, 1.55f, 0.0f};
  bad_skel.ankle_l_pos = {0.0f, 1.55f, 0.0f};
  Vec3 eye = init_eye, aim = init_aim;
  Matrix view = init_view, vp = init_vp;
  CK(!AdjustSelectCamera(2, false, bad_skel, eye, aim, view, vp));
  CK(eye == init_eye && aim == init_aim);
}

void TestSuitSelectFraming() {
  const Vec3 head{0.0f, 1.50f, 0.0f};
  SkeletonFrame skel{};
  skel.head_pos = head;
  skel.eye0_pos = {-0.03f, 1.52f, -0.08f};
  skel.eye1_pos = {0.03f, 1.52f, -0.08f};
  skel.ankle_r_pos = {-0.10f, 0.10f, 0.0f};
  skel.ankle_l_pos = {0.10f, 0.10f, 0.0f};

  const Vec3 init_eye{0.30f, 1.50f, -1.00f};
  const Vec3 init_aim{-0.06f, 1.48f, 0.00f};
  const float d0 = std::sqrt(Dot(Sub(init_eye, init_aim), Sub(init_eye, init_aim)));

  // Wide and telephoto portrait FOVs: lowers aim to mid-torso and pulls back cleanly, preserving view*proj.
  for (float fovy : {0.62f, 0.265f}) {
    const Matrix proj = MakePerspectiveLH(fovy, 16.0f / 9.0f, 0.1f, 50.0f);
    const Matrix init_view = MakeLookAtLH(init_eye, init_aim);
    const Matrix init_vp = Mul4x4(init_view, proj);
    Vec3 eye = init_eye, aim = init_aim;
    Matrix view = init_view, vp = init_vp;
    CK(AdjustSuitSelectCamera(skel, eye, aim, view, vp));
    const float expected_aim_y = head[1] - kSuitAimDropRatio * (head[1] - 0.10f);
    CK(Near(aim[1], expected_aim_y));
    const float d1 = std::sqrt(Dot(Sub(eye, aim), Sub(eye, aim)));
    CK(d1 >= d0 * kSuitMinPullbackScale - 1e-4f && d1 <= kSuitMaxDistanceM + 1e-4f);
    if (fovy < 0.30f) {
      CK(d1 > 3.5f && d1 < 5.0f);
    }
    CK(eye[0] > head[0]);  // preserves original front-3/4 viewing side
    const Matrix expected_vp = Mul4x4(view, proj);
    for (int i = 0; i < 16; ++i) CK(Near(vp[i], expected_vp[i]));
  }

  // Fallback when ankles are uninitialized: still zooms out cleanly using kSuitFallbackDropYM.
  SkeletonFrame no_ankles = skel;
  no_ankles.ankle_r_pos = {0.0f, 1.50f, 0.0f};
  no_ankles.ankle_l_pos = {0.0f, 1.50f, 0.0f};
  const Matrix proj = MakePerspectiveLH(0.265f, 16.0f / 9.0f, 0.1f, 50.0f);
  const Matrix init_view = MakeLookAtRH(init_eye, init_aim);
  const Matrix init_vp = Mul4x4(init_view, proj);
  Vec3 eye = init_eye, aim = init_aim;
  Matrix view = init_view, vp = init_vp;
  CK(AdjustSuitSelectCamera(no_ankles, eye, aim, view, vp));
  CK(Near(aim[1], head[1] - kSuitAimDropRatio * kSuitFallbackDropYM));
  const Matrix expected_vp = Mul4x4(view, proj);
  for (int i = 0; i < 16; ++i) CK(Near(vp[i], expected_vp[i]));
}

}  // namespace

int main() {
  TestInvertAndLookAtConventions();
  TestP1EyesNoOpAndHeadFraming();
  TestP2MirrorPreservesDistanceAndSwapsSide();
  TestFeetFramingAndBoundsGuard();
  TestSuitSelectFraming();
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
