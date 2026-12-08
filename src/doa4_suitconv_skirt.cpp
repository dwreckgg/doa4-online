// Suit converter (X041 Stage 1): K1 skirt collider fit, a port of skirt_fit.py:22-111 (oracle_041/scripts_snapshot/
// skirt_fit.py, SHA-1 ac827c68454c10a254a171a8e9efe66474a522c3) following oracle_041/census/CENSUS.md Table 1. Pure C++.
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_skirt.h"

#include <bit>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_cloth.h"
#include "doa4_suitconv_num.h"

namespace doa4::suitconv::skirt {

using core::Assert;
using core::Vec3;

namespace {

using Blob = std::vector<uint8_t>;

be::Reader Rd(const Blob& b) { return be::Reader(std::span<const uint8_t>(b.data(), b.size())); }

int32_t I32(const Blob& b, int64_t o) { return static_cast<int32_t>(Rd(b).U32(o)); }

Vec3 F3(const Blob& b, int64_t o) {
  const std::vector<uint32_t> w = Rd(b).U32s(o, 3);
  return Vec3{double(std::bit_cast<float>(w[0])), double(std::bit_cast<float>(w[1])), double(std::bit_cast<float>(w[2]))};
}

void PutF3(Blob& b, int64_t o, const Vec3& v) {
  uint32_t w[3];
  for (int c = 0; c < 3; ++c) w[c] = std::bit_cast<uint32_t>(num::PackF32(v[c]));
  const size_t p = be::ResolveOffset(o, b.size(), 12);
  for (int c = 0; c < 3; ++c)
    for (int i = 0; i < 4; ++i) b[p + 4 * c + i] = static_cast<uint8_t>(w[c] >> (8 * (3 - i)));
}

void PutF(Blob& b, int64_t o, double x) { be::PackIntoU32(b, o, std::bit_cast<uint32_t>(num::PackF32(x))); }

Vec3 Add(const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

// K1-01: np.linalg.norm of a 1-D 3-vector (OpenBLAS ddot -> num::NpDotFused).
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }

// K1-08: np.linalg.norm(q, axis=1) row norm (add.reduce -> num::NpSumLastAxis).
double NormRow(const Vec3& v) {
  const double sq[3] = {v[0] * v[0], v[1] * v[1], v[2] * v[2]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 3)));
}

// K1-03: (P - p0) @ uu (OpenBLAS cblas_dgemv -> cloth::Gemv3 for N > 1, ddot -> num::NpDotFused for N == 1).
std::vector<double> MatVec(const std::vector<Vec3>& A, const Vec3& uu) {
  std::vector<double> tt(A.size());
  if (A.size() == 1) {
    tt[0] = num::NpDotFused(A[0].data(), uu.data(), 3);
  } else {
    for (size_t i = 0; i < A.size(); ++i) tt[i] = cloth::Gemv3(A[i], uu);
  }
  return tt;
}

// K1-07: numpy 1.26.3 DOUBLE_remainder (loops_arithm_fp.dispatch.c.src) for Python/numpy floored `% 360`.
double NpRemainder(double a, double b) {
  double r = std::fmod(a, b);
  if (r != 0.0 && ((r < 0.0) != (b < 0.0))) {
    r += b;
    if (r == b) r = 0.0;
  }
  return r;
}

// physics_port.py:_shapes (lines 1115-1144): walk up to 40 collider records, keeping types 1, 2, 4, 9 whose bone(s) are in bones.
struct Shape {
  int64_t at = 0;
  int32_t type = 0;
  int32_t bone = 0;
  bool bound = false;
  Vec3 c{};
  Vec3 p0{};
  Vec3 p1{};
  int64_t r_at = 0;
  int64_t h_at = 0;
};

std::vector<Shape> Shapes(const Blob& blob, int64_t C, const core::PyDict<int64_t, Vec3>& bones) {
  const be::Reader rd = Rd(blob);
  const int64_t chain = C + static_cast<int64_t>(rd.U32(C + 0x38));
  int64_t at = chain;
  std::vector<Shape> rows;
  for (int it = 0; it < 40; ++it) {
    const int32_t t = I32(blob, at), b = I32(blob, at + 4);
    if ((t == 1 || t == 2 || t == 4 || t == 9) && bones.Contains(b)) {
      Shape r;
      r.at = at;
      r.type = t;
      r.bone = b;
      r.bound = rd.U32(at + 0x14) != 0;
      bool keep = true;
      if (t == 2) {
        r.c = Add(F3(blob, at + 0x30), bones.At(b));
        r.r_at = at + 0x3C;
      } else if (t == 4) {
        r.c = Add(F3(blob, at + 0x30), bones.At(b));
        r.h_at = at + 0x40;
      } else if (t == 1) {
        r.p0 = Add(F3(blob, at + 0x30), bones.At(b));
        r.p1 = Add(r.p0, F3(blob, at + 0x40));
        r.r_at = at + 0x4C;
      } else if (bones.Contains(I32(blob, at + 0x60))) {
        r.p0 = Add(F3(blob, at + 0x30), bones.At(b));
        r.p1 = Add(F3(blob, at + 0x50), bones.At(I32(blob, at + 0x60)));
        r.r_at = at + 0x64;
      } else {
        keep = false;
      }
      if (keep) rows.push_back(r);
    }
    const int64_t nxt = static_cast<int64_t>(rd.U32(at + 8));
    if (!nxt) break;
    at = chain + nxt;
  }
  return rows;
}

// skirt_fit.py:_pct_dir (lines 22-24): p90 radial distance within +/-30 degrees of a0.
std::optional<double> PctDir(const std::vector<Vec3>& q, const std::vector<double>& ang, double a0, double p = 90.0) {
  std::vector<double> dists;
  for (size_t i = 0; i < q.size(); ++i) {
    const double d = NpRemainder((ang[i] - a0) + 180.0, 360.0) - 180.0;
    if (d * d < 900.0) dists.push_back(NormRow(q[i]));
  }
  if (dists.size() < 8) return std::nullopt;
  return num::NpPercentileLinear(std::move(dists), p);
}

// skirt_fit.py:fit (lines 27-97, default margin=0.006, thighs=True).
void Fit(Blob& out, int64_t C, const core::PyDict<int64_t, Vec3>& bones,
         const std::map<int64_t, std::vector<Vec3>>& legs, const std::vector<Vec3>& hips, double top_y,
         double margin = 0.006) {
  const std::vector<Shape> rows = Shapes(out, C, bones);

  // Thigh capsules (types 1 and 9 on bones present in legs).
  for (const Shape& r : rows) {
    if (r.bound || (r.type != 1 && r.type != 9)) continue;
    const auto lit = legs.find(r.bone);
    if (lit == legs.end()) continue;
    const double side = (r.bone == 6) ? 1.0 : -1.0;
    const std::vector<Vec3>& P = lit->second;
    const Vec3 ax = Sub(r.p1, r.p0);
    const double L = Norm1D(ax);  // K1-01
    const Vec3 uu{ax[0] / L, ax[1] / L, ax[2] / L};  // K1-02
    std::vector<Vec3> A(P.size());
    for (size_t i = 0; i < P.size(); ++i) A[i] = Sub(P[i], r.p0);
    const std::vector<double> tt = MatVec(A, uu);  // K1-03
    std::vector<Vec3> q;
    const double t_lo = 0.1 * L, t_hi = 0.9 * L;
    for (size_t i = 0; i < P.size(); ++i) {
      if (tt[i] >= t_lo && tt[i] <= t_hi) {
        q.push_back(Vec3{A[i][0] - tt[i] * uu[0], A[i][1] - tt[i] * uu[1], A[i][2] - tt[i] * uu[2]});  // K1-04
      }
    }
    if (q.size() < 40) continue;
    std::vector<double> ang;
    ang.reserve(q.size());
    for (const Vec3& v : q) ang.push_back(num::NpDegrees(num::Atan2(v[0] * side, v[2])));  // K1-05, K1-06
    const std::optional<double> front = PctDir(q, ang, 0.0);
    const std::optional<double> back = PctDir(q, ang, 180.0);
    if (!front || !back) continue;
    const double shift = (*back - *front) / 2.0;  // K1-10
    const double r_old = Rd(out).F32(r.r_at);
    const double r_new = (*front + *back) / 2.0 + margin;
    if (r_new >= r_old && shift <= 0.0) continue;
    const int64_t offs[2] = {0x30, 0x50};
    const int noffs = (r.type == 1) ? 1 : 2;
    for (int k = 0; k < noffs; ++k) {
      const Vec3 x = F3(out, r.at + offs[k]);
      PutF3(out, r.at + offs[k], Vec3{x[0], x[1], x[2] - shift});
    }
    PutF(out, r.r_at, r_new);
  }

  // Hip ellipsoids (type 4 on bone 2), one per side.
  const Vec3& b2 = bones.At(2);
  const double hip_y_lo = b2[1] - 0.12;
  std::vector<Vec3> H;
  for (const Vec3& p : hips) {
    if (p[1] <= top_y && p[1] >= hip_y_lo) H.push_back(p);
  }
  for (const Shape& r : rows) {
    if (r.bound || r.type != 4 || r.bone != 2) continue;
    const Vec3 c_old = F3(out, r.at + 0x30);
    const Vec3 h_old = F3(out, r.h_at);
    const double side = (c_old[0] >= 0.0) ? 1.0 : -1.0;
    std::vector<double> sz, sx;
    const double hx6 = 0.6 * h_old[0], hy6 = 0.6 * h_old[1], hz6 = 0.6 * h_old[2];
    for (const Vec3& hp : H) {
      const Vec3 s = Sub(hp, b2);
      if (std::fabs(s[1] - c_old[1]) < hy6) {
        if (std::fabs(s[0] - c_old[0]) < hx6) sz.push_back(s[2]);
        if (std::fabs(s[2] - c_old[2]) < hz6 && s[0] * side > 0.0) sx.push_back(s[0] * side);
      }
    }
    if (sz.size() < 20 || sx.size() < 20) continue;
    const double z0 = num::NpPercentileLinear(sz, 3.0) - margin;                // K1-11
    const double z1 = num::NpPercentileLinear(std::move(sz), 97.0) + margin;    // K1-12
    const double outer = num::NpPercentileLinear(std::move(sx), 97.0) + margin; // K1-13
    const double inner = c_old[0] * side - h_old[0];                            // K1-14
    const Vec3 c{side * (outer + inner) / 2.0, c_old[1], (z0 + z1) / 2.0};
    const Vec3 h{(outer - inner) / 2.0, h_old[1], (z1 - z0) / 2.0};
    PutF3(out, r.at + 0x30, c);
    PutF3(out, r.h_at, h);
  }

  // Hip-joint spheres (type 2 on bone 2): shrink to a point inside the joint.
  for (const Shape& r : rows) {
    if (r.bound || r.type != 2 || r.bone != 2) continue;
    (void)Rd(out).F32(r.r_at);
    PutF(out, r.r_at, 0.005);
  }
}

}  // namespace

// skirt_fit.py:fit_chunk (lines 100-111).
std::vector<uint8_t> FitChunk(const std::vector<uint8_t>& chunk, const core::PyDict<int64_t, core::Vec3>& bones,
                              const core::Vec3& bind_own, const std::map<int64_t, std::vector<core::Vec3>>& legs,
                              const std::vector<core::Vec3>& hips) {
  Blob out = chunk;
  auto u = [&](int64_t o) { return static_cast<int64_t>(Rd(out).U32(o)); };
  const int64_t ncloths = u(0x18);
  for (int64_t ci = 0; ci < ncloths; ++ci) {
    const int64_t C = u(u(0x1C) + 4 * ci);
    const int64_t fg = C + u(C + 0x2C);
    const int64_t pin_base = fg + u(fg + 0x18);
    const int64_t npins = u(fg + 0x1C);
    std::vector<Vec3> pins;
    pins.reserve(static_cast<size_t>(npins));
    for (int64_t k = 0; k < npins; ++k) pins.push_back(F3(out, pin_base + 32 * k));
    Assert(!pins.empty(), "a cloth with no pins");
    double max_y = pins[0][1];
    for (size_t k = 1; k < pins.size(); ++k)
      if (pins[k][1] > max_y) max_y = pins[k][1];
    const double top_y = max_y + bind_own[1];  // K1-15
    Fit(out, C, bones, legs, hips, top_y);
  }
  return out;
}

}  // namespace doa4::suitconv::skirt
