// Pure C++ Character Select camera framing for DOAX2 Level 3 accessory preview (P2 mirror + FEET view).
// Zero SDK/Windows headers; consumed by doa4_doa2u_hooks.cpp and tests/host/acc_camera_host_test.cpp.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace doa4::acc_camera {

using Vec3 = std::array<float, 3>;
using Matrix = std::array<float, 16>;  // row-major 4x4, row-vector form: p_view = [x,y,z,1] * view

// DOA4 select-box camera & bone palette addresses (matching src/doa2u_runtime.cpp & src/doa4_doa2u_eyes.h).
inline constexpr uint32_t kBoxRecords = 0x82E762B0u;
inline constexpr uint32_t kBoxRecordStride = 36u;
inline constexpr uint32_t kBoxEnable = 0x831035F4u;
inline constexpr uint32_t kCameraRecords = 0x8320D110u;
inline constexpr uint32_t kCameraStride = 4336u;
inline constexpr uint32_t kCameraCount = 5u;
inline constexpr std::array<uint32_t, 4> kCameraGroups = {168u, 184u, 400u, 528u};
inline constexpr std::array<uint32_t, 4> kCameraGroupWords = {3u, 3u, 16u, 16u};  // 38 words total

inline constexpr uint32_t kPalettes = 0x8302F090u;
inline constexpr uint32_t kPaletteStride = 2048u;
inline constexpr uint32_t kHeadBoneOffset = 1u * 64u;
inline constexpr uint32_t kAnkleRBoneOffset = 3u * 64u;
inline constexpr uint32_t kAnkleLBoneOffset = 9u * 64u;
inline constexpr uint32_t kEye0BoneOffset = 17u * 64u;
inline constexpr uint32_t kEye1BoneOffset = 21u * 64u;

inline constexpr float kHeadTargetHeightM = 0.30f;
inline constexpr float kHeadMinPullbackScale = 1.02f;
inline constexpr float kHeadMaxPullbackScale = 2.20f;
inline constexpr float kHeadMaxDistanceM = 3.50f;
inline constexpr float kHeadAimLiftM = 0.025f;
inline constexpr float kHeadAimAboveBoneM = 0.042f;

// Level 2 DOAX2 swimsuit color/variant preview zoom-out: frames head through upper/mid thighs so
// both swimsuit top and bottom are clearly visible before confirming a color variant.
inline constexpr float kSuitTargetHeightM = 1.12f;
inline constexpr float kSuitMinPullbackScale = 1.60f;
inline constexpr float kSuitMaxDistanceM = 6.00f;
inline constexpr float kSuitFallbackDropYM = 1.48f;
inline constexpr float kSuitAimDropRatio = 0.27f;
inline constexpr float kSuitMaxLatScale = 2.50f;

// Lei Fang (12, slot 3) and Lisa (15, slot 6) wear DOAX2 side head ornaments on their left (+X) side;
// the other 7 girls (including Christie 20) wear them on their right (-X) side.
inline constexpr bool HeadUsesLeftSide(uint8_t character) {
  return character == 12u || character == 15u;
}

inline constexpr float kFeetTargetHeightM = 0.58f;
inline constexpr float kFeetMinTargetWidthM = 0.85f;
inline constexpr float kFeetAnkleSpanScale = 2.60f;
inline constexpr float kFeetMinDistanceM = 1.30f;
inline constexpr float kFeetMaxDistanceM = 4.50f;
inline constexpr float kFeetFallbackDistanceM = 2.20f;
inline constexpr float kFeetHeightRatio = 0.26f;
inline constexpr float kFeetAimDropM = 0.03f;

struct SkeletonFrame {
  Vec3 head_pos{};
  Vec3 eye0_pos{};
  Vec3 eye1_pos{};
  Vec3 ankle_r_pos{};
  Vec3 ankle_l_pos{};
};

inline bool FiniteVec3(const Vec3& v) {
  return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

inline bool FiniteMat(const Matrix& m) {
  for (float v : m) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

inline Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 Add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 Scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

inline Vec3 Cross(const Vec3& a, const Vec3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline bool Normalize(const Vec3& v, Vec3* out) {
  const double len2 = double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2];
  if (!(len2 > 1e-12)) return false;
  const double inv = 1.0 / std::sqrt(len2);
  *out = {static_cast<float>(v[0] * inv), static_cast<float>(v[1] * inv), static_cast<float>(v[2] * inv)};
  return true;
}

inline Matrix Mul4x4(const Matrix& a, const Matrix& b) {
  Matrix out{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      double s = 0.0;
      for (int k = 0; k < 4; ++k) s += double(a[r * 4 + k]) * double(b[k * 4 + c]);
      out[r * 4 + c] = static_cast<float>(s);
    }
  }
  return out;
}

// Invert an affine 4x4 row-vector view matrix (col 3 = [0, 0, 0, 1]^T).
inline bool InvertAffineView(const Matrix& v, Matrix* out) {
  const double a00 = v[0], a01 = v[1], a02 = v[2];
  const double a10 = v[4], a11 = v[5], a12 = v[6];
  const double a20 = v[8], a21 = v[9], a22 = v[10];

  const double c00 = a11 * a22 - a12 * a21;
  const double c01 = -(a10 * a22 - a12 * a20);
  const double c02 = a10 * a21 - a11 * a20;

  const double c10 = -(a01 * a22 - a02 * a21);
  const double c11 = a00 * a22 - a02 * a20;
  const double c12 = -(a00 * a21 - a01 * a20);

  const double c20 = a01 * a12 - a02 * a11;
  const double c21 = -(a00 * a12 - a02 * a10);
  const double c22 = a00 * a11 - a01 * a10;

  const double det = a00 * c00 + a01 * c01 + a02 * c02;
  if (!(std::fabs(det) > 1e-8)) return false;
  const double inv = 1.0 / det;

  Matrix inv_m{};
  // inv(A) = adj(A) / det = transpose(cofactor) / det
  inv_m[0] = static_cast<float>(c00 * inv);
  inv_m[1] = static_cast<float>(c10 * inv);
  inv_m[2] = static_cast<float>(c20 * inv);
  inv_m[3] = 0.0f;

  inv_m[4] = static_cast<float>(c01 * inv);
  inv_m[5] = static_cast<float>(c11 * inv);
  inv_m[6] = static_cast<float>(c21 * inv);
  inv_m[7] = 0.0f;

  inv_m[8] = static_cast<float>(c02 * inv);
  inv_m[9] = static_cast<float>(c12 * inv);
  inv_m[10] = static_cast<float>(c22 * inv);
  inv_m[11] = 0.0f;

  // row3_inv = -row3 * inv3x3
  const double tx = v[12], ty = v[13], tz = v[14];
  inv_m[12] = static_cast<float>(-(tx * inv_m[0] + ty * inv_m[4] + tz * inv_m[8]));
  inv_m[13] = static_cast<float>(-(tx * inv_m[1] + ty * inv_m[5] + tz * inv_m[9]));
  inv_m[14] = static_cast<float>(-(tx * inv_m[2] + ty * inv_m[6] + tz * inv_m[10]));
  inv_m[15] = 1.0f;
  *out = inv_m;
  return FiniteMat(*out);
}

// Build a row-vector LookAt view matrix from (new_eye, new_aim) that preserves the handedness
// (LH vs RH z-sign and determinant sign) of `old_view`.
inline bool BuildLookAtMatchingConvention(const Vec3& old_eye, const Vec3& old_aim, const Matrix& old_view,
                                          const Vec3& new_eye, const Vec3& new_aim, Matrix* out_view) {
  Vec3 old_dir{};
  Vec3 new_dir{};
  if (!Normalize(Sub(old_aim, old_eye), &old_dir)) return false;
  if (!Normalize(Sub(new_aim, new_eye), &new_dir)) return false;

  const Vec3 r_old{old_view[0], old_view[4], old_view[8]};
  const Vec3 u_old{old_view[1], old_view[5], old_view[9]};
  const Vec3 f_old{old_view[2], old_view[6], old_view[10]};
  const float z_sign = (Dot(f_old, old_dir) >= 0.0f) ? 1.0f : -1.0f;
  const float det_sign = (Dot(Cross(r_old, u_old), f_old) >= 0.0f) ? 1.0f : -1.0f;

  const Vec3 f_new = Scale(new_dir, z_sign);
  const Vec3 world_up{0.0f, 1.0f, 0.0f};
  Vec3 r_new{};
  if (z_sign > 0.0f) {
    if (!Normalize(Cross(world_up, new_dir), &r_new)) return false;
  } else {
    if (!Normalize(Cross(new_dir, world_up), &r_new)) return false;
  }
  Vec3 u_new = (z_sign > 0.0f) ? Cross(new_dir, r_new) : Cross(r_new, new_dir);
  if (!Normalize(u_new, &u_new)) return false;
  if (det_sign < 0.0f) {
    r_new = Scale(r_new, -1.0f);
  }

  Matrix v{};
  v[0] = r_new[0];
  v[1] = u_new[0];
  v[2] = f_new[0];
  v[3] = 0.0f;

  v[4] = r_new[1];
  v[5] = u_new[1];
  v[6] = f_new[1];
  v[7] = 0.0f;

  v[8] = r_new[2];
  v[9] = u_new[2];
  v[10] = f_new[2];
  v[11] = 0.0f;

  v[12] = -Dot(new_eye, r_new);
  v[13] = -Dot(new_eye, u_new);
  v[14] = -Dot(new_eye, f_new);
  v[15] = 1.0f;
  if (!FiniteMat(v)) return false;
  *out_view = v;
  return true;
}

// Adjusts a Character Select camera for Level 3 accessory preview:
//   - active_row == 2 (FEET): frames both ankles/sandals from a flattering front 3/4 view (both P1 & P2).
//   - active_row == 0 (HEAD): auto-faces the side of the head where the girl's DOAX2 side ornaments sit
//     (`mirror = is_p2_side != head_left_side`), lifts aim slightly and pulls back (FOV-aware) so full
//     tiaras/crowns and side flowers/bows fit cleanly inside the portrait box on all 9 girls.
//   - active_row == 1 (EYES): on P2 (`is_p2_side == true`), mirrors across the sagittal plane to match P1;
//     on P1 (`is_p2_side == false`), no-op (returns false; keeps DOA4's crisp default face framing).
inline bool AdjustSelectCamera(uint8_t active_row, bool is_p2_side, const SkeletonFrame& skel, Vec3& eye, Vec3& aim,
                               Matrix& view, Matrix& view_proj, bool head_left_side = false) {
  if (active_row > 2u) return false;
  if (active_row == 1u && !is_p2_side) return false;
  if (!FiniteVec3(eye) || !FiniteVec3(aim) || !FiniteMat(view) || !FiniteMat(view_proj)) return false;
  if (!FiniteVec3(skel.head_pos)) return false;

  Matrix inv_view{};
  if (!InvertAffineView(view, &inv_view)) return false;
  const Matrix proj = Mul4x4(inv_view, view_proj);
  if (!FiniteMat(proj)) return false;

  const Vec3 old_eye = eye;
  const Vec3 old_aim = aim;
  Vec3 new_eye = old_eye;
  Vec3 new_aim = old_aim;

  if (active_row == 2u) {
    // FEET framing: verify ankle bone positions look sane relative to head.
    if (!FiniteVec3(skel.ankle_r_pos) || !FiniteVec3(skel.ankle_l_pos)) return false;
    const Vec3 feet_mid = Scale(Add(skel.ankle_r_pos, skel.ankle_l_pos), 0.5f);
    const float drop_y = skel.head_pos[1] - feet_mid[1];
    const float dx_hf = skel.head_pos[0] - feet_mid[0];
    const float dz_hf = skel.head_pos[2] - feet_mid[2];
    if (drop_y < 0.60f || drop_y > 2.20f || (dx_hf * dx_hf + dz_hf * dz_hf) > 2.25f) return false;

    Vec3 dir_xz{old_eye[0] - skel.head_pos[0], 0.0f, old_eye[2] - skel.head_pos[2]};
    if (!Normalize(dir_xz, &dir_xz)) {
      dir_xz = {old_eye[0] - old_aim[0], 0.0f, old_eye[2] - old_aim[2]};
      if (!Normalize(dir_xz, &dir_xz)) return false;
    }

    // Compute FOV-aware camera distance from the extracted projection matrix (proj[0]=cot(fovX/2),
    // proj[5]=cot(fovY/2)) so both sandals/ankles fit cleanly in frame regardless of portrait telephoto FOV.
    const float ankle_sep = std::hypot(skel.ankle_r_pos[0] - skel.ankle_l_pos[0],
                                       skel.ankle_r_pos[2] - skel.ankle_l_pos[2]);
    const float target_w = std::max(kFeetMinTargetWidthM, ankle_sep * kFeetAnkleSpanScale);
    const float cot_x = std::fabs(proj[0]);
    const float cot_y = std::fabs(proj[5]);
    float dist = kFeetFallbackDistanceM;
    if (cot_x > 0.1f && cot_y > 0.1f) {
      const float d_vert = 0.5f * kFeetTargetHeightM * cot_y;
      const float d_horiz = 0.5f * target_w * cot_x;
      dist = std::max(d_vert, d_horiz);
    }
    if (dist < kFeetMinDistanceM) dist = kFeetMinDistanceM;
    if (dist > kFeetMaxDistanceM) dist = kFeetMaxDistanceM;

    new_aim = {feet_mid[0], feet_mid[1] - kFeetAimDropM, feet_mid[2]};
    new_eye = {feet_mid[0] + dir_xz[0] * dist, feet_mid[1] + dist * kFeetHeightRatio,
               feet_mid[2] + dir_xz[2] * dist};
  } else {
    const bool want_mirror = (active_row == 0u) ? (is_p2_side != head_left_side) : is_p2_side;
    const Vec3 old_right{view[0], 0.0f, view[8]};
    Vec3 old_right_xz{};
    float lat = 0.0f;
    if (Normalize(old_right, &old_right_xz)) {
      lat = Dot(Sub(old_aim, skel.head_pos), old_right_xz);
    }

    Vec3 base_eye = old_eye;
    Vec3 base_aim = old_aim;
    Vec3 base_right_xz = old_right_xz;

    if (want_mirror) {
      // Sagittal-plane mirror so the accessory side faces the camera cleanly while preserving HUD clearance.
      if (!FiniteVec3(skel.eye0_pos) || !FiniteVec3(skel.eye1_pos)) return false;
      Vec3 side_xz{skel.eye1_pos[0] - skel.eye0_pos[0], 0.0f, skel.eye1_pos[2] - skel.eye0_pos[2]};
      if (!Normalize(side_xz, &side_xz)) return false;

      const Vec3 d_xz{old_eye[0] - skel.head_pos[0], 0.0f, old_eye[2] - skel.head_pos[2]};
      if (Dot(d_xz, d_xz) < 1e-6f) return false;
      const float proj_side = Dot(d_xz, side_xz);
      const Vec3 d_xz_new = Sub(d_xz, Scale(side_xz, 2.0f * proj_side));

      base_eye = {skel.head_pos[0] + d_xz_new[0], old_eye[1], skel.head_pos[2] + d_xz_new[2]};

      Matrix probe_view{};
      const Vec3 head_aim{skel.head_pos[0], old_aim[1], skel.head_pos[2]};
      if (BuildLookAtMatchingConvention(old_eye, old_aim, view, base_eye, head_aim, &probe_view) &&
          Normalize({probe_view[0], 0.0f, probe_view[8]}, &base_right_xz)) {
        base_aim = {skel.head_pos[0] + lat * base_right_xz[0], old_aim[1], skel.head_pos[2] + lat * base_right_xz[2]};
      } else {
        base_aim = head_aim;
        base_right_xz = {};
      }
    }

    if (active_row == 0u) {
      // HEAD framing: lift aim toward the crown and pull back (FOV-aware) so full tiaras/crowns and side
      // ornaments stay comfortably inside the portrait frame without drifting behind the menu plates.
      const Vec3 to_eye = Sub(base_eye, base_aim);
      const float old_dist = std::sqrt(Dot(to_eye, to_eye));
      Vec3 back_dir{};
      if (!(old_dist > 1e-3f) || !Normalize(to_eye, &back_dir)) return false;

      const float cot_y = std::fabs(proj[5]);
      float want_dist = (cot_y > 0.1f) ? (0.5f * kHeadTargetHeightM * cot_y) : (old_dist * kHeadMinPullbackScale);
      const float min_dist = old_dist * kHeadMinPullbackScale;
      const float max_dist = std::min(kHeadMaxDistanceM, old_dist * kHeadMaxPullbackScale);
      if (want_dist < min_dist) want_dist = min_dist;
      if (want_dist > max_dist) want_dist = max_dist;
      const float scale = want_dist / old_dist;

      const float aim_y = std::max(base_aim[1] + kHeadAimLiftM, skel.head_pos[1] + kHeadAimAboveBoneM);
      const float scaled_lat = lat * scale;
      if (Dot(base_right_xz, base_right_xz) > 0.5f) {
        new_aim = {skel.head_pos[0] + scaled_lat * base_right_xz[0], aim_y,
                   skel.head_pos[2] + scaled_lat * base_right_xz[2]};
      } else {
        new_aim = {base_aim[0], aim_y, base_aim[2]};
      }
      new_eye = Add(new_aim, Scale(back_dir, want_dist));
    } else {
      new_eye = base_eye;
      new_aim = base_aim;
    }
  }

  Matrix new_view{};
  if (!BuildLookAtMatchingConvention(old_eye, old_aim, view, new_eye, new_aim, &new_view)) return false;
  const Matrix new_vp = Mul4x4(new_view, proj);
  if (!FiniteMat(new_vp)) return false;

  eye = new_eye;
  aim = new_aim;
  view = new_view;
  view_proj = new_vp;
  return true;
}

// Zooms out the Character Select portrait camera while choosing a DOAX2 swimsuit color variant (Level 2)
// so both swimsuit top and bottom fit cleanly in frame while keeping DOA4's original viewing angle.
inline bool AdjustSuitSelectCamera(const SkeletonFrame& skel, Vec3& eye, Vec3& aim, Matrix& view, Matrix& view_proj) {
  if (!FiniteVec3(eye) || !FiniteVec3(aim) || !FiniteMat(view) || !FiniteMat(view_proj)) return false;
  if (!FiniteVec3(skel.head_pos)) return false;

  Matrix inv_view{};
  if (!InvertAffineView(view, &inv_view)) return false;
  const Matrix proj = Mul4x4(inv_view, view_proj);
  if (!FiniteMat(proj)) return false;

  const Vec3 old_eye = eye;
  const Vec3 old_aim = aim;
  const Vec3 to_eye = Sub(old_eye, old_aim);
  const float old_dist = std::sqrt(Dot(to_eye, to_eye));
  Vec3 back_dir{};
  if (!(old_dist > 1e-3f) || !Normalize(to_eye, &back_dir)) return false;

  float drop_y = kSuitFallbackDropYM;
  if (FiniteVec3(skel.ankle_r_pos) && FiniteVec3(skel.ankle_l_pos)) {
    const Vec3 feet_mid = Scale(Add(skel.ankle_r_pos, skel.ankle_l_pos), 0.5f);
    const float dy = skel.head_pos[1] - feet_mid[1];
    const float dx_hf = skel.head_pos[0] - feet_mid[0];
    const float dz_hf = skel.head_pos[2] - feet_mid[2];
    if (dy >= 0.60f && dy <= 2.20f && (dx_hf * dx_hf + dz_hf * dz_hf) <= 2.25f) {
      drop_y = dy;
    }
  }

  const float cot_y = std::fabs(proj[5]);
  float want_dist = (cot_y > 0.1f) ? (0.5f * kSuitTargetHeightM * cot_y) : (old_dist * 2.20f);
  const float min_dist = old_dist * kSuitMinPullbackScale;
  if (want_dist < min_dist) want_dist = min_dist;
  if (want_dist > kSuitMaxDistanceM) want_dist = kSuitMaxDistanceM;
  const float scale = want_dist / old_dist;

  Vec3 old_right_xz{};
  float lat = 0.0f;
  const bool has_right = Normalize({view[0], 0.0f, view[8]}, &old_right_xz);
  if (has_right) {
    lat = Dot(Sub(old_aim, skel.head_pos), old_right_xz);
  }

  const float aim_y = skel.head_pos[1] - kSuitAimDropRatio * drop_y;
  const float scaled_lat = lat * std::min(scale, kSuitMaxLatScale);
  Vec3 new_aim = has_right
                     ? Vec3{skel.head_pos[0] + scaled_lat * old_right_xz[0], aim_y,
                            skel.head_pos[2] + scaled_lat * old_right_xz[2]}
                     : Vec3{old_aim[0], aim_y, old_aim[2]};
  Vec3 new_eye = Add(new_aim, Scale(back_dir, want_dist));

  Matrix new_view{};
  if (!BuildLookAtMatchingConvention(old_eye, old_aim, view, new_eye, new_aim, &new_view)) return false;
  const Matrix new_vp = Mul4x4(new_view, proj);
  if (!FiniteMat(new_vp)) return false;

  eye = new_eye;
  aim = new_aim;
  view = new_view;
  view_proj = new_vp;
  return true;
}

}  // namespace doa4::acc_camera
