// Suit converter (X041 Stage 1): S2F Kokoro sarong port, a port of active S2F paths in sarong_r5.py
// (oracle_041/scripts_snapshot/sarong_r5.py:28-336, 452-483, 560-617, 1110-1150, SHA-1
// c9566ca92d5dd4bc8310733f1badee54ff9ca44d) following oracle_041/census/CENSUS.md Table 3. Pure C++.
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_sarong.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <span>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_cloth.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sort.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::suitconv::sarong {

using core::Assert;
using core::Vec3;

namespace {

using Blob = std::vector<uint8_t>;
using Vec2 = std::array<double, 2>;

be::Reader Rd(std::span<const uint8_t> b) { return be::Reader(b); }

int32_t I32(std::span<const uint8_t> b, int64_t o) { return static_cast<int32_t>(Rd(b).U32(o)); }

Vec3 F3(std::span<const uint8_t> b, int64_t o) {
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

void PutI32(Blob& b, int64_t o, int32_t v) { be::PackIntoU32(b, o, static_cast<uint32_t>(v)); }

Vec3 Add(const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
  return Vec3{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// 1-D np.linalg.norm(v) (OpenBLAS ddot -> num::NpDotFused; S2F-01, S2F-03, S2F-08, S2F-12, S2F-26).
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }

// 2-D row norm np.linalg.norm(A, axis=1) (add.reduce -> num::NpSumLastAxis; S2F-09, S2F-11, S2F-13, S2F-14, S2F-19, S2F-21, S2F-24).
double NormRow3(const Vec3& v) {
  const double sq[3] = {v[0] * v[0], v[1] * v[1], v[2] * v[2]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 3)));
}

// 2-D row norm for (N, 2) arrays (S2F-15, S2F-16).
double NormRow2(const Vec2& v) {
  const double sq[2] = {v[0] * v[0], v[1] * v[1]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 2)));
}

// (N, 3) @ (3,) dispatch: cloth::Gemv3 for N > 1, num::NpDotFused for N == 1 (S2F-06, S2F-08, S2F-10, S2F-12, S2F-18).
std::vector<double> MatVec3(std::span<const Vec3> A, const Vec3& u) {
  std::vector<double> out(A.size());
  if (A.size() == 1) {
    out[0] = num::NpDotFused(A[0].data(), u.data(), 3);
  } else {
    for (size_t i = 0; i < A.size(); ++i) out[i] = cloth::Gemv3(A[i], u);
  }
  return out;
}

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

// sarong_r5.py:records (lines 43-52) + shapes (lines 55-77): walk up to 64 records, keep types 1, 2, 4, 8, 9.
std::vector<Shape> Shapes(std::span<const uint8_t> blob, int64_t C, const core::PyDict<int64_t, Vec3>& bones) {
  const be::Reader rd = Rd(blob);
  const int64_t chain = C + static_cast<int64_t>(rd.U32(C + 0x38));
  int64_t at = chain;
  std::vector<Shape> rows;
  for (int it = 0; it < 64; ++it) {
    const int32_t t = I32(blob, at), b = I32(blob, at + 4);
    if ((t == 1 || t == 2 || t == 4 || t == 8 || t == 9) && bones.Contains(b)) {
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
      } else if (t == 8) {
        r.c = Add(F3(blob, at + 0x30), bones.At(b));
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

// sarong_r5.py:inside (lines 91-108, S2F-05..S2F-08).
std::vector<bool> Inside(std::span<const uint8_t> blob, const Shape& row, std::span<const Vec3> P) {
  const size_t n = P.size();
  std::vector<bool> ins(n, false);
  if (n == 0) return ins;
  if (row.type == 4) {
    const Vec3 h = F3(blob, row.h_at);
    for (size_t i = 0; i < n; ++i) {
      const double dx = (P[i][0] - row.c[0]) / h[0];
      const double dy = (P[i][1] - row.c[1]) / h[1];
      const double dz = (P[i][2] - row.c[2]) / h[2];
      const double sq[3] = {dx * dx, dy * dy, dz * dz};
      ins[i] = num::NpSumLastAxis(std::span<const double>(sq, 3)) < 1.0;  // S2F-05
    }
    return ins;
  }
  if (row.type == 8) return InsideType8(blob, row.at, row.c, P);  // S2F-06
  const double r = Rd(blob).F32(row.r_at);
  const double r2 = r * r;
  if (row.type == 2) {
    for (size_t i = 0; i < n; ++i) {
      const Vec3 d = Sub(P[i], row.c);
      const double sq[3] = {d[0] * d[0], d[1] * d[1], d[2] * d[2]};
      ins[i] = num::NpSumLastAxis(std::span<const double>(sq, 3)) < r2;  // S2F-07
    }
    return ins;
  }
  const Vec3 ax = Sub(row.p1, row.p0);
  const double L = Norm1D(ax);  // S2F-08
  const Vec3 uu{ax[0] / L, ax[1] / L, ax[2] / L};
  std::vector<Vec3> A(n);
  for (size_t i = 0; i < n; ++i) A[i] = Sub(P[i], row.p0);
  const std::vector<double> tt = MatVec3(A, uu);
  for (size_t i = 0; i < n; ++i) {
    const Vec3 q{A[i][0] - tt[i] * uu[0], A[i][1] - tt[i] * uu[1], A[i][2] - tt[i] * uu[2]};
    const double sq[3] = {q[0] * q[0], q[1] * q[1], q[2] * q[2]};
    ins[i] = (tt[i] >= 0.0) && (tt[i] <= L) && (num::NpSumLastAxis(std::span<const double>(sq, 3)) < r2);
  }
  return ins;
}

// sarong_r5.py:push_out (lines 111-144, S2F-09..S2F-12).
std::vector<Vec3> PushOut(std::span<const uint8_t> blob, const Shape& row, std::span<const Vec3> P, double margin) {
  if (row.type == 8) return PushOutType8(blob, row.at, row.c, P, margin);  // S2F-10
  const std::vector<bool> ins = Inside(blob, row, P);
  std::vector<size_t> idx;
  for (size_t i = 0; i < P.size(); ++i)
    if (ins[i]) idx.push_back(i);
  std::vector<Vec3> Q(P.begin(), P.end());
  if (idx.empty()) return Q;
  if (row.type == 4) {
    const Vec3 h = F3(blob, row.h_at);
    const Vec3 hm{h[0] + margin, h[1] + margin, h[2] + margin};
    for (size_t i : idx) {
      const Vec3 v{(P[i][0] - row.c[0]) / h[0], (P[i][1] - row.c[1]) / h[1], (P[i][2] - row.c[2]) / h[2]};
      const double nv = NormRow3(v);  // S2F-09
      for (int c = 0; c < 3; ++c) Q[i][c] = row.c[c] + (v[c] / nv) * hm[c];
    }
    return Q;
  }
  const double r = Rd(blob).F32(row.r_at) + margin;
  if (row.type == 2) {
    for (size_t i : idx) {
      const Vec3 v = Sub(P[i], row.c);
      const double nv = NormRow3(v);  // S2F-11
      for (int c = 0; c < 3; ++c) Q[i][c] = row.c[c] + (v[c] / nv) * r;
    }
    return Q;
  }
  const Vec3 ax = Sub(row.p1, row.p0);
  const double L = Norm1D(ax);  // S2F-12
  const Vec3 uu{ax[0] / L, ax[1] / L, ax[2] / L};
  std::vector<Vec3> A(idx.size());
  for (size_t m = 0; m < idx.size(); ++m) A[m] = Sub(P[idx[m]], row.p0);
  const std::vector<double> tt = MatVec3(A, uu);
  for (size_t m = 0; m < idx.size(); ++m) {
    const size_t i = idx[m];
    const Vec3 foot{row.p0[0] + tt[m] * uu[0], row.p0[1] + tt[m] * uu[1], row.p0[2] + tt[m] * uu[2]};
    const Vec3 v = Sub(P[i], foot);
    const double nv = NormRow3(v);
    for (int c = 0; c < 3; ++c) Q[i][c] = foot[c] + (v[c] / nv) * r;
  }
  return Q;
}

// sarong_r5.py:_fit_ellipsoid (lines 162-165, S2F-13).
Vec3 FitEllipsoid(std::span<const Vec3> Q, const Vec3& c, const Vec3& a, double p, double margin) {
  std::vector<double> d(Q.size());
  for (size_t i = 0; i < Q.size(); ++i)
    d[i] = NormRow3(Vec3{(Q[i][0] - c[0]) / a[0], (Q[i][1] - c[1]) / a[1], (Q[i][2] - c[2]) / a[2]});
  const double s = num::NpPercentileLinear(std::move(d), p);
  return Vec3{a[0] * s + margin, a[1] * s + margin, a[2] * s + margin};
}

// sarong_r5.py:_excess (lines 168-172, S2F-14).
double Excess(std::span<const Vec3> Q, const Vec3& c, const Vec3& h) {
  std::vector<double> vals(Q.size());
  for (size_t i = 0; i < Q.size(); ++i) {
    const Vec3 q = Sub(Q[i], c);
    const double e = NormRow3(Vec3{q[0] / h[0], q[1] / h[1], q[2] / h[2]});
    const double nq = NormRow3(q);
    const double den = (e > 1e-6) ? e : 1e-6;
    const double fac = std::max(1.0 / den - 1.0, 0.0);
    vals[i] = nq * fac;
  }
  return num::NpMean1D(vals);
}

struct SearchResult {
  double ex = 0.0;
  Vec3 c{};
  Vec3 h{};
};

// sarong_r5.py:_search (lines 175-193).
SearchResult Search(std::span<const Vec3> band, const Vec3& c0, double base, std::span<const double> dxs,
                    std::span<const double> dzs, std::span<const double> kys, std::span<const double> ratios,
                    double cover, double margin, double top_max, double side, std::span<const double> dys,
                    double bottom_min) {
  bool has_best = false;
  SearchResult best;
  for (double dx : dxs) {
    for (double dy : dys) {
      for (double dz : dzs) {
        const Vec3 c{c0[0] + dx * side, c0[1] + dy, c0[2] + dz};
        std::vector<Vec3> front;
        for (const Vec3& pt : band)
          if (pt[2] > c[2]) front.push_back(pt);
        for (double ky : kys) {
          for (double rt : ratios) {
            const Vec3 a{base, ky, base * rt};
            const Vec3 h = FitEllipsoid(band, c, a, cover, margin);
            if (c[1] + h[1] > top_max || c[1] - h[1] < bottom_min) continue;
            const double ex = Excess(front, c, h);
            if (!has_best || ex < best.ex) {
              has_best = true;
              best = SearchResult{ex, c, h};
            }
          }
        }
      }
    }
  }
  Assert(has_best, "no ellipsoid fits the limits");
  return best;
}

struct Search8Result {
  double ex = 0.0;
  Vec2 c{};
  Vec2 r{};
};

// sarong_r5.py:_search8 (lines 196-213, S2F-15, S2F-16).
Search8Result Search8(std::span<const Vec3> band, const Vec3& c0, double base, std::span<const double> dxs,
                      std::span<const double> dzs, std::span<const double> ratios, double cover, double margin,
                      double side) {
  std::vector<Vec2> q2;
  q2.reserve(band.size());
  for (const Vec3& pt : band) q2.push_back(Vec2{pt[0], pt[2]});
  bool has_best = false;
  Search8Result best;
  for (double dx : dxs) {
    for (double dz : dzs) {
      const Vec2 c{c0[0] + dx * side, c0[2] + dz};
      std::vector<Vec2> front;
      for (const Vec2& pt : q2)
        if (pt[1] > c[1]) front.push_back(pt);
      for (double rt : ratios) {
        const Vec2 a{base, base * rt};
        std::vector<double> d(q2.size());
        for (size_t i = 0; i < q2.size(); ++i) d[i] = NormRow2(Vec2{(q2[i][0] - c[0]) / a[0], (q2[i][1] - c[1]) / a[1]});
        const double sc = num::NpPercentileLinear(std::move(d), cover);  // S2F-15
        const Vec2 r{a[0] * sc + margin, a[1] * sc + margin};
        std::vector<double> vals(front.size());
        for (size_t i = 0; i < front.size(); ++i) {
          const Vec2 q{front[i][0] - c[0], front[i][1] - c[1]};
          const double e = NormRow2(Vec2{q[0] / r[0], q[1] / r[1]});
          const double nq = NormRow2(q);
          const double den = (e > 1e-6) ? e : 1e-6;
          vals[i] = nq * std::max(1.0 / den - 1.0, 0.0);
        }
        const double ex = num::NpMean1D(vals);  // S2F-16
        if (!has_best || ex < best.ex) {
          has_best = true;
          best = Search8Result{ex, c, r};
        }
      }
    }
  }
  Assert(has_best, "no cylinder fits the limits");
  return best;
}

// sarong_r5.py:_write_cyl8 (lines 216-229).
void WriteCyl8(Blob& blob, int64_t at, int64_t template_at, const Vec3& centre_local, double rx, double hl, double rz) {
  const uint32_t size = Rd(blob).U32(at + 0xC);
  const uint32_t tmpl_size = Rd(blob).U32(template_at + 0xC);
  Assert(size >= 0x90 && tmpl_size >= 0x90, "slot too small for a type-8 record");
  const size_t at_p = be::ResolveOffset(at, blob.size(), size);
  const size_t tmpl_p = be::ResolveOffset(template_at, blob.size(), 0x90);
  Assert(at_p + size <= tmpl_p + 0x20 || tmpl_p + 0x90 <= at_p, "type-8 slot overlaps template");
  std::array<uint8_t, 0x1C> keep;
  std::memcpy(keep.data(), blob.data() + at_p + 4, 0x1C);
  std::fill(blob.begin() + at_p + 0x20, blob.begin() + at_p + size, uint8_t{0});
  std::memcpy(blob.data() + at_p + 0x20, blob.data() + tmpl_p + 0x20, 0x70);
  PutI32(blob, at, 8);
  std::memcpy(blob.data() + at_p + 4, keep.data(), 0x1C);
  PutF3(blob, at + 0x30, centre_local);
  PutF3(blob, at + 0x40, Vec3{0.0, 1.0, 0.0});
  PutF3(blob, at + 0x50, Vec3{0.0, 0.0, 1.0});
  PutF3(blob, at + 0x60, Vec3{rx, hl, rz});
}

// sarong_r5.py:thigh_skin (lines 246-259, S2F-17..S2F-19).
std::vector<Vec3> ThighSkin(std::span<const Vec3> body, const core::PyDict<int64_t, Vec3>& bones, int64_t b) {
  const Vec3& b2 = bones.At(2);
  const Vec3& b6 = bones.At(6);
  const Vec3& b7 = bones.At(7);
  const Vec3& b3 = bones.At(3);
  const Vec3& b12 = bones.At(12);
  const Vec3& b13 = bones.At(13);
  const Vec3& b9 = bones.At(9);
  const std::array<int64_t, 7> seg_keys = {2, 6, 7, 3, 12, 13, 9};
  const std::array<std::pair<Vec3, Vec3>, 7> segs = {{
      {b2, b2},
      {b6, b7},
      {b7, b3},
      {b3, Add(b3, Vec3{0.0, -0.09, 0.1})},
      {b12, b13},
      {b13, b9},
      {b9, Add(b9, Vec3{0.0, -0.09, 0.1})},
  }};
  std::vector<Vec3> low;
  const double y_cut = b2[1] - 0.02;
  for (const Vec3& p : body)
    if (p[1] < y_cut) low.push_back(p);
  const size_t n = low.size();
  std::array<std::vector<double>, 7> dists;
  for (size_t s = 0; s < 7; ++s) {
    const Vec3& a_ = segs[s].first;
    const Vec3& b_ = segs[s].second;
    const Vec3 ab = Sub(b_, a_);
    const double ab2 = num::NpDotFused(ab.data(), ab.data(), 3);  // S2F-17
    const double denom = std::max(ab2, 1e-9);
    std::vector<Vec3> A(n);
    for (size_t i = 0; i < n; ++i) A[i] = Sub(low[i], a_);
    const std::vector<double> proj = MatVec3(A, ab);  // S2F-18
    dists[s].resize(n);
    for (size_t i = 0; i < n; ++i) {
      double t = proj[i] / denom;
      if (t < 0.0) t = 0.0;
      else if (t > 1.0) t = 1.0;
      const Vec3 foot{a_[0] + t * ab[0], a_[1] + t * ab[1], a_[2] + t * ab[2]};
      dists[s][i] = NormRow3(Sub(low[i], foot));  // S2F-19
    }
  }
  const int64_t other = (b == 12) ? 6 : 12;
  std::vector<Vec3> out;
  for (size_t i = 0; i < n; ++i) {
    const double col[7] = {dists[0][i], dists[1][i], dists[2][i], dists[3][i], dists[4][i], dists[5][i], dists[6][i]};
    const int64_t own = seg_keys[static_cast<size_t>(num::NpArgmin(std::span<const double>(col, 7)))];  // S2F-19
    if (own == b || (own == other && std::fabs(low[i][0]) < 0.003)) out.push_back(low[i]);
  }
  return out;
}

// sarong_r5.py:refit (lines 262-336, S2F-20..S2F-24).
void Refit(Blob& blob, int64_t C, const core::PyDict<int64_t, Vec3>& bones,
           const std::map<int64_t, std::vector<Vec3>>& legs, std::span<const Vec3> body, double margin = 0.005,
           double cover = 97.0) {
  constexpr double kThighTop = 0.0;
  constexpr double kThighBot = -0.20;
  constexpr double kThighCover = 98.0;
  constexpr double kHipBand = 0.05;
  constexpr double kHipBottom = -0.10;

  const Vec3& b2 = bones.At(2);
  const double hy = b2[1];
  const std::vector<Shape> all_rows = Shapes(blob, C, bones);
  std::vector<Shape> hipE, bridges, hipS, waist8;
  for (const Shape& r : all_rows) {
    if (r.bound) continue;
    if (r.type == 4 && r.bone == 2) hipE.push_back(r);
    if (r.type == 9 && (r.bone == 6 || r.bone == 12)) bridges.push_back(r);
    if (r.type == 2 && r.bone == 2) hipS.push_back(r);
    if (r.type == 8) waist8.push_back(r);
  }
  Assert(hipE.size() == 2 && bridges.size() == 2 && hipS.size() == 2 && waist8.size() == 1, "sarong layout expected");

  const std::vector<Vec3>& leg6 = legs.at(6);
  const std::vector<Vec3>& leg12 = legs.at(12);
  std::vector<Vec3> skin;
  skin.reserve(body.size() + leg6.size() + leg12.size());
  skin.insert(skin.end(), body.begin(), body.end());
  skin.insert(skin.end(), leg6.begin(), leg6.end());
  skin.insert(skin.end(), leg12.begin(), leg12.end());

  // Hip ellipsoids (bone 2).
  const double hip_dxs[3] = {0.0, 0.01, 0.02};
  const std::vector<double> hip_dzs = num::NpArange(-0.02, 0.0201, 0.005);   // S2F-20
  const double hip_kys[4] = {0.06, 0.08, 0.10, 0.12};
  const std::vector<double> hip_ratios = num::NpArange(0.6, 1.01, 0.05);     // S2F-20
  const double hip_dys[3] = {0.02, 0.01, 0.0};
  for (const Shape& r : hipE) {
    const double side = (r.c[0] > 0.0) ? 1.0 : -1.0;
    std::vector<Vec3> band;
    for (const Vec3& p : skin)
      if (std::fabs(p[1] - hy) < kHipBand && p[0] * side > -0.005) band.push_back(p);
    Assert(!band.empty(), "r5 refit: empty hip band");
    double zmin = band[0][2], zmax = band[0][2];
    for (size_t i = 1; i < band.size(); ++i) {
      if (band[i][2] < zmin) zmin = band[i][2];
      if (band[i][2] > zmax) zmax = band[i][2];
    }
    const Vec3 c0{r.c[0], r.c[1], 0.5 * (zmin + zmax)};
    double base = std::fabs(band[0][0] - c0[0]);
    for (size_t i = 1; i < band.size(); ++i) {
      const double v = std::fabs(band[i][0] - c0[0]);
      if (v > base) base = v;
    }
    const SearchResult res = Search(band, c0, base, hip_dxs, hip_dzs, hip_kys, hip_ratios, cover, margin, hy + 0.20,
                                    side, hip_dys, hy + kHipBottom);
    PutF3(blob, r.at + 0x30, Sub(res.c, b2));
    PutF3(blob, r.h_at, res.h);
  }

  // Thigh-tops: type-9 bridges -> type-8 vertical elliptic cylinders.
  const double th_dxs[5] = {-0.01, -0.005, 0.0, 0.005, 0.01};
  const std::vector<double> th_dzs = num::NpArange(-0.02, 0.0201, 0.005);    // S2F-20
  const std::vector<double> th_ratios = num::NpArange(0.9, 1.61, 0.05);      // S2F-20
  for (const Shape& r : bridges) {
    const int64_t b = r.bone;
    const Vec3& bb = bones.At(b);
    const double side = (bb[0] > 0.0) ? 1.0 : -1.0;
    const std::vector<Vec3>& leg_b = legs.at(b);
    const std::vector<Vec3> ts = ThighSkin(body, bones, b);
    std::vector<Vec3> band;
    const double y_hi = hy + kThighTop, y_lo = hy + kThighBot;
    for (const Vec3& p : leg_b)
      if (p[1] < y_hi && p[1] > y_lo) band.push_back(p);
    for (const Vec3& p : ts)
      if (p[1] < y_hi && p[1] > y_lo) band.push_back(p);
    Assert(!band.empty(), "r5 refit: empty thigh band");
    double xmin = band[0][0], xmax = band[0][0], zmin = band[0][2], zmax = band[0][2];
    for (size_t i = 1; i < band.size(); ++i) {
      if (band[i][0] < xmin) xmin = band[i][0];
      if (band[i][0] > xmax) xmax = band[i][0];
      if (band[i][2] < zmin) zmin = band[i][2];
      if (band[i][2] > zmax) zmax = band[i][2];
    }
    const Vec3 c0{0.5 * (xmin + xmax), 0.0, 0.5 * (zmin + zmax)};
    const double base = 0.5 * (xmax - xmin);
    const Search8Result res = Search8(band, c0, base, th_dxs, th_dzs, th_ratios, kThighCover, margin, side);
    const Vec3 c{res.c[0], hy + 0.5 * (kThighTop + kThighBot), res.c[1]};
    const double hl = 0.5 * (kThighTop - kThighBot);
    WriteCyl8(blob, r.at, waist8[0].at, Sub(c, bb), res.r[0], hl, res.r[1]);
  }

  // Hip spheres: shrink inside skin (radius = nearest skin - 2 mm).
  for (const Shape& r : hipS) {
    const double r0 = Rd(blob).F32(r.r_at);
    Assert(!skin.empty(), "r5 refit: empty skin");
    double d = NormRow3(Sub(skin[0], r.c));  // S2F-21
    for (size_t i = 1; i < skin.size(); ++i) {
      const double di = NormRow3(Sub(skin[i], r.c));
      if (di < d) d = di;
    }
    const double r1 = std::min(r0, std::max(0.02, d - 0.002));
    PutF(blob, r.r_at, r1);
  }

  // Bound shapes: grow leg-group ellipsoid bounds if needed to contain the new thigh-tops.
  const std::vector<Shape> rows2 = Shapes(blob, C, bones);
  const std::vector<double> g = num::Pcg64Uniform2Pi(5, 400);  // S2F-22
  std::array<double, 400> cg, sg;
  for (size_t k = 0; k < 400; ++k) {
    cg[k] = num::Cos(g[k]);  // S2F-23
    sg[k] = num::Sin(g[k]);
  }
  for (const Shape& r : bridges) {
    const Shape* new_row = nullptr;
    for (const Shape& q : rows2)
      if (q.at == r.at) {
        new_row = &q;
        break;
      }
    Assert(new_row != nullptr, "r5 refit: new thigh-top record not found");
    const Frame8 f = ReadFrame8(blob, new_row->at);
    std::vector<Vec3> surf;
    surf.reserve(1200);
    for (double yy : {-1.0, 0.0, 1.0}) {
      const double yhl = yy * f.hl;
      const Vec3 yv{yhl * f.y[0], yhl * f.y[1], yhl * f.y[2]};
      for (size_t k = 0; k < 400; ++k) {
        const double cx = cg[k] * f.rx;
        const double sz = sg[k] * f.rz;
        Vec3 pt;
        for (int m = 0; m < 3; ++m) pt[m] = ((new_row->c[m] + cx * f.x[m]) + sz * f.z[m]) + yv[m];
        surf.push_back(pt);
      }
    }
    for (const Shape& q : rows2) {
      if (!q.bound || q.bone != r.bone) continue;
      Assert(q.type == 4, "r5: leg group bound expected to be an ellipsoid");
      const Vec3 h = F3(blob, q.h_at);
      double need = 0.0;
      for (size_t i = 0; i < surf.size(); ++i) {
        const double v = NormRow3(Vec3{(surf[i][0] - q.c[0]) / h[0], (surf[i][1] - q.c[1]) / h[1], (surf[i][2] - q.c[2]) / h[2]});
        if (i == 0 || v > need) need = v;
      }
      if (need > 1.0) {  // S2F-24
        PutF3(blob, q.h_at, Vec3{(h[0] * need) * 1.02, (h[1] * need) * 1.02, (h[2] * need) * 1.02});
      }
      const std::vector<bool> ins = Inside(blob, q, surf);
      bool all_ok = true;
      for (bool ok : ins)
        if (!ok) {
          all_ok = false;
          break;
        }
      Assert(all_ok, "a thigh-top reaches outside its leg group bound");
    }
  }
}

// sarong_r5.py:unstick (lines 561-577): 8 rounds, margin 0.004, types 1/2/4/8/9.
void Unstick(Blob& blob, int64_t C, const core::PyDict<int64_t, Vec3>& bones, const Vec3& bind_own,
             double margin = 0.004) {
  const be::Reader rd = Rd(blob);
  const int64_t gd = C + static_cast<int64_t>(rd.U32(C + 0x24));
  const int64_t no = static_cast<int64_t>(rd.U32(gd + 0x20));
  const int64_t nn = static_cast<int64_t>(rd.U32(gd + 0x24));
  const int64_t node_base = gd + no;
  Assert(node_base >= 0 && static_cast<uint64_t>(node_base) <= blob.size() &&
             static_cast<uint64_t>(nn) <= (blob.size() - static_cast<uint64_t>(node_base)) / 48u,
         "r5 unstick: node table exceeds chunk");
  std::vector<Vec3> N;
  N.reserve(static_cast<size_t>(nn));
  for (int64_t k = 0; k < nn; ++k) N.push_back(Add(F3(blob, gd + no + 48 * k), bind_own));
  const int64_t fg = C + static_cast<int64_t>(rd.U32(C + 0x2C));
  const int64_t pin_base = fg + static_cast<int64_t>(rd.U32(fg + 0x18));
  const int64_t npins = static_cast<int64_t>(rd.U32(fg + 0x1C));
  std::set<int64_t> pinned;
  for (int64_t k = 0; k < npins; ++k) {
    const int64_t raw = static_cast<int64_t>(rd.U32(pin_base + 32 * k + 0x14)) - no;
    pinned.insert(raw >= 0 ? raw / 48 : -(((-raw) + 47) / 48));
  }
  const std::vector<Shape> all_rows = Shapes(blob, C, bones);
  std::vector<Shape> rows;
  for (const Shape& r : all_rows)
    if (!r.bound) rows.push_back(r);
  std::vector<int64_t> free_idx;
  std::vector<Vec3> P_free;
  for (int64_t k = 0; k < nn; ++k) {
    if (!pinned.count(k)) {
      free_idx.push_back(k);
      P_free.push_back(N[static_cast<size_t>(k)]);
    }
  }
  for (int round = 0; round < 8; ++round) {
    for (const Shape& r : rows) P_free = PushOut(blob, r, P_free, margin);
  }
  for (size_t idx = 0; idx < free_idx.size(); ++idx) {
    const int64_t k = free_idx[idx];
    PutF3(blob, gd + no + 48 * k, Sub(P_free[idx], bind_own));
  }
}

}  // namespace

// sarong_r5.py:frame8 (lines 80-88, S2F-01..S2F-04).
Frame8 ReadFrame8(std::span<const uint8_t> blob, int64_t at) {
  Vec3 Y = F3(blob, at + 0x40);
  const double ny = Norm1D(Y);  // S2F-01
  Y = Vec3{Y[0] / ny, Y[1] / ny, Y[2] / ny};
  Vec3 Z = F3(blob, at + 0x50);
  const double zy = num::NpDotFused(Z.data(), Y.data(), 3);  // S2F-02
  Z = Vec3{Z[0] - zy * Y[0], Z[1] - zy * Y[1], Z[2] - zy * Y[2]};
  const double nz = Norm1D(Z);  // S2F-03
  Z = Vec3{Z[0] / nz, Z[1] / nz, Z[2] / nz};
  const Vec3 X = Cross(Y, Z);  // S2F-04
  const be::Reader rd = Rd(blob);
  const double rx = rd.F32(at + 0x60);
  const double hl = rd.F32(at + 0x64);
  const double rz = rd.F32(at + 0x68);
  return Frame8{X, Y, Z, rx, hl, rz};
}

// sarong_r5.py:inside type-8 branch (lines 96-99, S2F-06).
std::vector<bool> InsideType8(std::span<const uint8_t> blob, int64_t at, const core::Vec3& center,
                              std::span<const core::Vec3> pts) {
  const size_t n = pts.size();
  std::vector<bool> ins(n, false);
  if (n == 0) return ins;
  const Frame8 f = ReadFrame8(blob, at);
  std::vector<Vec3> q(n);
  for (size_t i = 0; i < n; ++i) q[i] = Sub(pts[i], center);
  const std::vector<double> qy = MatVec3(q, f.y);
  const std::vector<double> qx = MatVec3(q, f.x);
  const std::vector<double> qz = MatVec3(q, f.z);
  for (size_t i = 0; i < n; ++i) {
    const double tx = qx[i] / f.rx;
    const double tz = qz[i] / f.rz;
    ins[i] = (std::fabs(qy[i]) <= f.hl) && (tx * tx + tz * tz < 1.0);
  }
  return ins;
}

// sarong_r5.py:push_out type-8 branch (lines 124-132, S2F-10).
std::vector<core::Vec3> PushOutType8(std::span<const uint8_t> blob, int64_t at, const core::Vec3& center,
                                     std::span<const core::Vec3> pts, double margin) {
  const std::vector<bool> ins = InsideType8(blob, at, center, pts);
  std::vector<size_t> idx;
  for (size_t i = 0; i < pts.size(); ++i)
    if (ins[i]) idx.push_back(i);
  std::vector<Vec3> Q(pts.begin(), pts.end());
  if (idx.empty()) return Q;
  const Frame8 f = ReadFrame8(blob, at);
  std::vector<Vec3> q(idx.size());
  for (size_t m = 0; m < idx.size(); ++m) q[m] = Sub(pts[idx[m]], center);
  const std::vector<double> y = MatVec3(q, f.y);
  const std::vector<double> x = MatVec3(q, f.x);
  const std::vector<double> z = MatVec3(q, f.z);
  for (size_t m = 0; m < idx.size(); ++m) {
    const double tx = x[m] / f.rx;
    const double tz = z[m] / f.rz;
    const double e = std::sqrt(tx * tx + tz * tz) + 1e-9;
    const double x2 = (x[m] / (e * f.rx)) * (f.rx + margin);
    const double z2 = (z[m] / (e * f.rz)) * (f.rz + margin);
    Vec3& dst = Q[idx[m]];
    for (int c = 0; c < 3; ++c) dst[c] = ((center[c] + y[m] * f.y[c]) + x2 * f.x[c]) + z2 * f.z[c];
  }
  return Q;
}

// sarong_r5.py:bend_native (lines 453-470, S2F-25).
void BendNative(std::vector<uint8_t>& blob, int64_t cloth_off) {
  const be::Reader rd = Rd(blob);
  const int64_t TH = cloth_off + static_cast<int64_t>(rd.U32(cloth_off + 0x34));
  const int64_t ta = static_cast<int64_t>(rd.U32(TH + 0x18));
  const int64_t na = static_cast<int64_t>(rd.U32(TH + 0x1C));
  std::vector<int64_t> seen;
  for (int64_t k = 0; k < na; ++k) {
    const int64_t e = TH + ta + 24 * k;
    const int64_t so = static_cast<int64_t>(rd.U32(e + 0x10));
    const int64_t sc = static_cast<int64_t>(rd.U32(e + 0x14) & 0xFFFFu);
    for (int64_t j = 0; j < sc; ++j) {
      const int64_t blk = TH + static_cast<int64_t>(rd.U32(TH + so + 4 * j));
      if (std::find(seen.begin(), seen.end(), blk) == seen.end()) seen.push_back(blk);
    }
  }
  const double r15 = num::NpRadians(15.0);
  const double r90 = num::NpRadians(90.0);
  for (int64_t blk : seen) {
    PutF(blob, blk + 0x10, r15);
    be::PackIntoU32(blob, blk + 0x14, 2u);
    PutF(blob, blk + 0x18, r15);
    PutF(blob, blk + 0x1C, r90);
    PutF(blob, blk + 0x30, 0.75);
  }
}

// sarong_r5.py:props_native (lines 474-483).
void PropsNative(std::vector<uint8_t>& blob, int64_t cloth_off) {
  const be::Reader rd = Rd(blob);
  const int64_t P = cloth_off + static_cast<int64_t>(rd.U32(cloth_off + 0x20));
  PutF(blob, P + 0x34, -0.025);
  PutF(blob, P + 0x38, 0.5);
  be::PackIntoU32(blob, P + 0x3C, rd.U32(P + 0x3C) & ~0x20u);
  PutF(blob, P + 0x40, 0.2);
  PutF(blob, P + 0x60, 0.75);
  PutF3(blob, P + 0x70, Vec3{0.0, 0.0, 0.0});
}

// sarong_r5.py:apply_chunk + apply_blob (lines 1111-1150, active S2F levers: refit -> bend -> props -> unstick).
std::vector<uint8_t> ApplyChunk(const std::vector<uint8_t>& chunk,
                                const std::vector<std::optional<core::Object>>& objects,
                                const core::Model& suit,
                                const core::PyDict<int64_t, core::Vec3>& bind4,
                                const core::PyDict<int64_t, int64_t>& chan2id,
                                int64_t cloth_owner,
                                bool unstick) {
  core::PyDict<int64_t, Vec3> bones;
  for (int64_t n = 0; n < 15; ++n)
    if (const int64_t* id = chan2id.Find(0x9000 + n)) bones.Set(n, bind4.At(*id));

  auto limb = [&](int64_t oid) {
    std::vector<Vec3> pts;
    for (size_t i = 0; i < objects.size(); ++i) {
      const auto& ob = objects[i];
      if (!ob || !(static_cast<int64_t>(i) == oid || std::find(ob->pal.begin(), ob->pal.end(), oid) != ob->pal.end()))
        continue;
      for (const core::Part* p : ob->ps)
        for (const core::Vert& v : p->verts) pts.push_back(v.pos);
    }
    return pts;
  };
  std::map<int64_t, std::vector<Vec3>> legs;
  for (int64_t b : {6, 12}) legs[b] = limb(chan2id.At(0x9000 + b));

  std::vector<Vec3> body;
  for (const auto& ob : objects) {
    if (!ob) continue;
    for (const core::Part* p : ob->ps) {
      if (p->model == &suit) continue;
      for (const core::Vert& v : p->verts) body.push_back(v.pos);
    }
  }

  Blob out = chunk;
  Assert(Rd(out).U32(0x18) == 1u, "r5: one cloth expected (the sarong)");
  const int64_t C = static_cast<int64_t>(Rd(out).U32(Rd(out).U32(0x1C)));
  Assert(C >= 0 && static_cast<size_t>(C) + 10 <= out.size() && std::memcmp(out.data() + C, "CLOTH_DATA", 10) == 0,
         "r5: CLOTH_DATA expected");
  Refit(out, C, bones, legs, body);
  BendNative(out, C);
  PropsNative(out, C);
  if (unstick) Unstick(out, C, bones, bind4.At(cloth_owner));
  return out;
}

// sarong_r5.py:relax(..., mode='free') (lines 589-617, S2F-26, S2F-27).
std::vector<uint8_t> RelaxFree(const std::vector<uint8_t>& chunk) {
  Blob out = chunk;
  const int64_t ncloths = static_cast<int64_t>(Rd(out).U32(0x18));
  const int64_t tbl = static_cast<int64_t>(Rd(out).U32(0x1C));
  for (int64_t ci = 0; ci < ncloths; ++ci) {
    const int64_t C = static_cast<int64_t>(Rd(out).U32(tbl + 4 * ci));
    const int64_t gd = C + static_cast<int64_t>(Rd(out).U32(C + 0x24));
    const int64_t no = static_cast<int64_t>(Rd(out).U32(gd + 0x20));
    const int64_t nn = static_cast<int64_t>(Rd(out).U32(gd + 0x24));
    const int64_t node_base = gd + no;
    Assert(node_base >= 0 && static_cast<uint64_t>(node_base) <= out.size() &&
               static_cast<uint64_t>(nn) <= (out.size() - static_cast<uint64_t>(node_base)) / 48u,
           "r5 relax: node table exceeds chunk");
    std::vector<Vec3> N;
    N.reserve(static_cast<size_t>(nn));
    for (int64_t k = 0; k < nn; ++k) N.push_back(F3(out, gd + no + 48 * k));
    const int64_t fg = C + static_cast<int64_t>(Rd(out).U32(C + 0x2C));
    const int64_t pin_base = fg + static_cast<int64_t>(Rd(out).U32(fg + 0x18));
    const int64_t npins = static_cast<int64_t>(Rd(out).U32(fg + 0x1C));
    std::set<int64_t> pinned;
    for (int64_t k = 0; k < npins; ++k) {
      const int64_t raw = static_cast<int64_t>(Rd(out).U32(pin_base + 32 * k + 0x14)) - no;
      pinned.insert(raw >= 0 ? raw / 48 : -(((-raw) + 47) / 48));
    }
    for (int64_t i = 0; i < nn; ++i) {
      const int64_t cnt = static_cast<int64_t>(Rd(out).U32(gd + no + 48 * i + 0x10));
      const int64_t off = static_cast<int64_t>(Rd(out).U32(gd + no + 48 * i + 0x14));
      for (int64_t s = 0; s < cnt; ++s) {
        const int64_t e = gd + off + 16 * s;
        const int64_t raw = static_cast<int64_t>(Rd(out).U32(e)) - no;
        const int64_t j = (raw >= 0) ? (raw / 48) : -1;
        Assert(j >= 0 && j < nn, "r5 relax: spring target outside the node table");
        if (pinned.count(i) || pinned.count(j)) continue;
        const double rest = Rd(out).F32(e + 4);
        const double dist = Norm1D(Sub(N[static_cast<size_t>(j)], N[static_cast<size_t>(i)]));  // S2F-26
        if (rest > 1e-6 && dist > rest * (1.0 + 1e-5)) PutF(out, e + 4, dist);                  // S2F-27
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// X042 Stage 2 (Task 2): Kokoro COS. 11 (vco_sk_c) Helena-style smooth sarong (k2_helena_v2).
// Port of oracle_042/scripts_snapshot/{gen_kokoro_k2v2.py, kokoro_helena_style.py, kokoro_sheet.py}.

namespace {

constexpr size_t kHelenaSheetObj = 5;
constexpr uint32_t kHelenaMapDecl = 2;
constexpr size_t kHelenaCols = 21;
constexpr size_t kHelenaRows = 16;

// retail_sheet.py:decl_positions (lines 455-468): decoded position + object's own joint - H_v.
std::pair<std::vector<Vec3>, uint32_t> HelenaDeclPositions(const core::Model& mv, size_t obj_idx, size_t decl_idx,
                                                           const Vec3& H_v) {
  Assert(obj_idx < mv.geo.size(), "sarong helena: object index out of bounds");
  const tpr::ObjGeo& og = mv.geo[obj_idx];
  Assert(decl_idx < og.decls.size(), "sarong helena: decl index out of bounds");
  const tpr::Decl& dc = og.decls[decl_idx];
  const uint32_t vb_idx = dc.Vb();
  Assert(vb_idx < mv.vbs.size(), "sarong helena: VBUF index out of bounds");
  const auto [base, vb_size] = tpr::BufSpan(mv.vbs[vb_idx]);
  (void)vb_size;
  const tpr::DeclElem* pe = nullptr;
  for (const tpr::DeclElem& e : dc.elems) {
    if (e.a == 0 && e.e == 0 && e.f == 0) {
      pe = &e;
      break;
    }
  }
  Assert(pe != nullptr, "sarong helena: decl has no position element");
  const uint32_t stride = dc.Stride();
  const uint32_t nverts = dc.head[5];
  if (nverts > 0u) {
    Assert(stride > 0u, "sarong helena: decl has zero vertex stride");
    Assert(base <= mv.x.data.size() &&
               static_cast<uint64_t>(nverts - 1u) <= (mv.x.data.size() - base) / static_cast<uint64_t>(stride),
           "sarong helena: decl vertex count exceeds XPR data size");
  }
  Vec3 own{0.0, 0.0, 0.0};
  if (const Vec3* j = mv.joint.Find(static_cast<int64_t>(obj_idx))) own = *j;
  std::vector<Vec3> pts(nverts);
  for (uint32_t j = 0; j < nverts; ++j) {
    const uint64_t off_u =
        static_cast<uint64_t>(base) + static_cast<uint64_t>(j) * static_cast<uint64_t>(stride) + static_cast<uint64_t>(pe->b);
    Assert(off_u <= mv.x.data.size(), "sarong helena: vertex offset out of bounds");
    const tpr::ElemValue ev = tpr::DecodeElem(mv.x.data, static_cast<int64_t>(off_u), pe->c);
    Assert(ev.n >= 3, "sarong helena: position element has fewer than 3 components");
    pts[j] = Vec3{(ev.v[0] + own[0]) - H_v[0], (ev.v[1] + own[1]) - H_v[1], (ev.v[2] + own[2]) - H_v[2]};
  }
  return {std::move(pts), stride};
}

struct SubmeshEntry {
  int64_t tex_id = -1;
  std::vector<uint32_t> verts;
};

// kokoro_sheet.py:submesh_verts (lines 97-115): meshes targeting (obj_idx, decl_idx) in mesh order.
std::vector<SubmeshEntry> HelenaSubmeshVerts(const core::Model& mv, size_t obj_idx, uint32_t decl_idx) {
  Assert(obj_idx < mv.geo.size(), "sarong helena: submesh object index out of bounds");
  const tpr::ObjGeo& og = mv.geo[obj_idx];
  Assert(decl_idx < og.decls.size(), "sarong helena: submesh decl index out of bounds");
  const tpr::Decl& dc = og.decls[decl_idx];
  const uint32_t ib_idx = dc.head[2];
  Assert(ib_idx < mv.ibs.size(), "sarong helena: IBUF index out of bounds");
  const auto [base, ib_size] = tpr::BufSpan(mv.ibs[ib_idx]);
  (void)ib_size;
  const be::Reader rdata(mv.x.data);
  std::vector<SubmeshEntry> out;
  for (const tpr::Bytes& mesh : og.meshes) {
    const std::vector<uint32_t> w = be::Reader(mesh).U32s(0, 8);
    if (w[2] != decl_idx) continue;
    const int64_t idx_off = static_cast<int64_t>(base) + 2LL * static_cast<int64_t>(w[4]);
    const std::vector<uint16_t> idx = rdata.U16s(idx_off, w[5]);
    const auto tris = core::StripTris(idx);
    const auto texs = tpr::MeshTextures(mesh);
    const int64_t tex_id = texs.empty() ? -1 : static_cast<int64_t>(texs[0].texture);
    std::set<uint32_t> uniq;
    for (const auto& t : tris) {
      uniq.insert(t[0]);
      uniq.insert(t[1]);
      uniq.insert(t[2]);
    }
    SubmeshEntry entry;
    entry.tex_id = tex_id;
    entry.verts.assign(uniq.begin(), uniq.end());
    out.push_back(std::move(entry));
  }
  return out;
}

// kokoro_sheet.py:cw_az (lines 89-90, 235-236): math.degrees(math.atan2(-x, z)) % 360.0.
double HelenaCwAz(const Vec3& p) { return num::PyFloorMod(num::NpDegrees(num::Atan2(-p[0], p[2])), 360.0); }

// retail_sheet.py:g1_nodes_and_writes (lines 1571-1593): GRID_WRITE {node -> [(decl, byte_off)]} relative to mc_tail.
std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> HelenaG1Writes(std::span<const uint8_t> mc_in,
                                                                              uint64_t C) {
  const be::Reader rmc(mc_in);
  Assert(C + 0x34u <= mc_in.size(), "sarong helena: CLOTH_DATA truncated before GRID_WRITE");
  const uint64_t gw_rel = rmc.U32(static_cast<int64_t>(C + 0x30));
  Assert(gw_rel <= mc_in.size() && C <= mc_in.size() - gw_rel, "sarong helena: GRID_WRITE offset out of bounds");
  const uint64_t gw = C + gw_rel;
  const uint64_t q_rel = rmc.U32(static_cast<int64_t>(gw + 0x1C));
  Assert(q_rel <= mc_in.size() && gw <= mc_in.size() - q_rel, "sarong helena: GRID_WRITE list offset out of bounds");
  uint64_t q = gw + q_rel;
  std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> writes;
  bool has_cur = false;
  uint32_t cur = 0;
  while (true) {
    const uint32_t w = rmc.U32(static_cast<int64_t>(q));
    if (w == 0xFFFFFFFFu) break;
    if ((w & 0x80000000u) != 0u) {
      has_cur = true;
      cur = w & 0x7FFFFFFFu;
    } else {
      Assert(has_cur, "sarong helena: GRID_WRITE destination before node header");
      writes[cur].emplace_back(w >> 24, w & 0xFFFFFFu);
    }
    q += 4u;
  }
  return writes;
}

using SarongGrid = std::array<std::array<Vec3, kHelenaRows>, kHelenaCols>;

// kokoro_sheet.py:extract_strands (lines 50-94): 21x16 bind sarong grid sorted clockwise by hem azimuth.
SarongGrid HelenaExtractStrands(std::span<const uint8_t> mc_in, uint64_t C, std::span<const Vec3> pts_mesh,
                                const std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>>& writes,
                                uint32_t map_decl, uint32_t stride) {
  Assert(stride != 0u, "sarong helena: zero vertex stride");
  const be::Reader rmc(mc_in);
  const uint64_t gd_rel = rmc.U32(static_cast<int64_t>(C + 0x24));
  const uint64_t td_rel = rmc.U32(static_cast<int64_t>(C + 0x34));
  Assert(gd_rel <= mc_in.size() && C <= mc_in.size() - gd_rel, "sarong helena: GRID_DATA offset out of bounds");
  Assert(td_rel <= mc_in.size() && C <= mc_in.size() - td_rel, "sarong helena: THREAD_DATA offset out of bounds");
  const uint64_t gd = C + gd_rel;
  const uint64_t td = C + td_rel;
  const uint32_t nodes_off = rmc.U32(static_cast<int64_t>(gd + 0x20));
  const uint64_t ta_rel = rmc.U32(static_cast<int64_t>(td + 0x18));
  Assert(ta_rel <= mc_in.size() && td <= mc_in.size() - ta_rel, "sarong helena: THREAD_DATA Table A out of bounds");
  const uint64_t ta_off = td + ta_rel;
  const uint32_t ta_cnt = rmc.U32(static_cast<int64_t>(td + 0x1C));
  Assert(ta_cnt == kHelenaCols, "sarong helena: expected 21 strands in THREAD_DATA Table A");

  std::map<uint32_t, Vec3> node_pos;
  for (const auto& [nid, ws] : writes) {
    std::vector<uint32_t> vs;
    for (const auto& [k, boff] : ws) {
      if (k == map_decl) vs.push_back(boff / stride);
    }
    Assert(!vs.empty(), "sarong helena: node writes no sarong decl vertices");
    std::vector<double> flat;
    flat.reserve(vs.size() * 3u);
    Assert(vs[0] < pts_mesh.size(), "sarong helena: written vertex index out of bounds");
    const Vec3& q0 = pts_mesh[vs[0]];
    double max_spread = 0.0;
    for (uint32_t v : vs) {
      Assert(v < pts_mesh.size(), "sarong helena: written vertex index out of bounds");
      const double sp = NormRow3(Sub(pts_mesh[v], q0));
      Assert(std::isfinite(sp) && (sp <= 1e-4), "sarong helena: written vertex spread exceeds 0.1 mm");
      if (sp > max_spread) max_spread = sp;
      flat.push_back(pts_mesh[v][0]);
      flat.push_back(pts_mesh[v][1]);
      flat.push_back(pts_mesh[v][2]);
    }
    Assert(std::isfinite(max_spread) && (max_spread <= 1e-4), "sarong helena: written vertex spread exceeds 0.1 mm");
    Vec3 mean{};
    num::NpMeanAxis0(flat, 3u, mean);
    node_pos.emplace(nid, mean);
  }

  std::vector<std::array<uint32_t, kHelenaRows>> strands(kHelenaCols);
  for (size_t si = 0; si < kHelenaCols; ++si) {
    const uint64_t rec = ta_off + si * 24u;
    const uint64_t e_rel = rmc.U32(static_cast<int64_t>(rec + 8u));
    const uint32_t e_cnt = rmc.U32(static_cast<int64_t>(rec + 12u));
    Assert(e_cnt == kHelenaRows, "sarong helena: expected strand length 16");
    Assert(e_rel <= mc_in.size() && td <= mc_in.size() - e_rel, "sarong helena: strand entries out of bounds");
    const uint64_t e_off = td + e_rel;
    for (size_t ei = 0; ei < kHelenaRows; ++ei) {
      const uint32_t raw = rmc.U32(static_cast<int64_t>(e_off + ei * 12u));
      Assert(raw >= nodes_off && (raw - nodes_off) % 48u == 0u, "sarong helena: strand node offset misaligned");
      const uint32_t nid = (raw - nodes_off) / 48u;
      Assert(node_pos.count(nid) != 0u, "sarong helena: strand node missing from GRID_WRITE");
      strands[si][ei] = nid;
    }
  }

  std::array<double, kHelenaCols> strand_az{};
  std::array<size_t, kHelenaCols> order{};
  for (size_t si = 0; si < kHelenaCols; ++si) {
    strand_az[si] = HelenaCwAz(node_pos.at(strands[si].back()));
    Assert(std::isfinite(strand_az[si]), "sarong helena: non-finite strand azimuth");
    order[si] = si;
  }
  std::stable_sort(order.begin(), order.end(),
                   [&](size_t a, size_t b) { return strand_az[a] < strand_az[b]; });

  SarongGrid G{};
  for (size_t c = 0; c < kHelenaCols; ++c) {
    const auto& s = strands[order[c]];
    for (size_t r = 0; r < kHelenaRows; ++r) {
      G[c][r] = node_pos.at(s[r]);
    }
  }
  return G;
}

}  // namespace

void ApplyHelenaStyle(core::Bytes* tpr_bytes, core::Bytes* cat_bytes) {
  Assert(tpr_bytes != nullptr && cat_bytes != nullptr, "sarong helena: null input buffer");

  // 1. Locate MULTI_CLOTH\0 and validate the 18-shape collider chain before touching any output.
  static constexpr uint8_t kMcMagic[12] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', '\0'};
  const auto mc_it = std::search(cat_bytes->begin(), cat_bytes->end(), std::begin(kMcMagic), std::end(kMcMagic));
  Assert(mc_it != cat_bytes->end(), "sarong helena: MULTI_CLOTH not found");
  const size_t mc_off = static_cast<size_t>(mc_it - cat_bytes->begin());
  const std::span<const uint8_t> mc_in(cat_bytes->data() + mc_off, cat_bytes->size() - mc_off);

  const be::Reader rmc(mc_in);
  Assert(rmc.U32(0x18) >= 1u, "sarong helena: MULTI_CLOTH has zero cloths");
  const uint64_t tbl_off = rmc.U32(0x1C);
  const uint64_t C = rmc.U32(static_cast<int64_t>(tbl_off));
  Assert(C + 0x3Cu <= mc_in.size() && std::memcmp(mc_in.data() + C, "CLOTH_DATA", 10) == 0,
         "sarong helena: CLOTH_DATA header missing or out of bounds");
  const uint64_t ch_rel = rmc.U32(static_cast<int64_t>(C + 0x38));
  Assert(ch_rel <= mc_in.size() && C <= mc_in.size() - ch_rel, "sarong helena: collider chain offset out of bounds");
  const uint64_t ch = C + ch_rel;

  struct ColliderRec {
    uint64_t off = 0;
    int32_t type = 0;
    int32_t bone = 0;
    uint32_t bnd = 0;
  };
  std::vector<ColliderRec> recs;
  std::set<uint64_t> seen_offs;
  uint64_t p = ch;
  for (int it = 0; it < 64; ++it) {
    Assert(seen_offs.insert(p).second, "sarong helena: cycle in collider chain");
    Assert(p + 0x18u <= mc_in.size(), "sarong helena: truncated collider record");
    const int32_t t = static_cast<int32_t>(rmc.U32(static_cast<int64_t>(p)));
    const int32_t bone = static_cast<int32_t>(rmc.U32(static_cast<int64_t>(p + 4u)));
    const uint32_t nxt = rmc.U32(static_cast<int64_t>(p + 8u));
    const uint32_t bnd = rmc.U32(static_cast<int64_t>(p + 0x14u));
    recs.push_back(ColliderRec{p, t, bone, bnd});
    if (nxt == 0u) break;
    Assert(static_cast<uint64_t>(nxt) <= mc_in.size() - ch, "sarong helena: collider next offset out of bounds");
    p = ch + static_cast<uint64_t>(nxt);
  }
  Assert(recs.size() == 18u, "sarong helena: expected 18 colliders in ht_skirt");

  // Validate expected collider record types and write extents up front.
  for (size_t idx = 0; idx < recs.size(); ++idx) {
    const ColliderRec& r = recs[idx];
    if (idx == 0) {
      Assert(r.type == 2, "sarong helena: collider [0] expected type 2");
      Assert(r.off + 0x40u <= mc_in.size(), "sarong helena: collider [0] truncated");
    } else if (idx == 2 || idx == 3 || idx == 4 || idx == 11) {
      Assert(r.type == 4, "sarong helena: hip/leg-bound collider expected type 4");
      Assert(r.off + 0x4Cu <= mc_in.size(), "sarong helena: ellipsoid collider truncated");
    } else if (idx == 5 || idx == 12) {
      Assert(r.type == 9, "sarong helena: bridge collider expected type 9");
      Assert(r.off + 0x68u <= mc_in.size(), "sarong helena: bridge collider truncated");
    } else if (idx == 6 || idx == 13 || idx == 10 || idx == 17) {
      Assert(r.type == 1, "sarong helena: capsule collider expected type 1");
      Assert(r.off + 0x50u <= mc_in.size(), "sarong helena: capsule collider truncated");
    } else if (idx == 7 || idx == 14 || idx == 8 || idx == 15 || idx == 9 || idx == 16) {
      Assert(r.type == 2, "sarong helena: sphere collider expected type 2");
      Assert(r.off + 0x40u <= mc_in.size(), "sarong helena: sphere collider truncated");
    }
  }

  // 2. Load un-tucked bind model, bone frames (sheet_bone = 2), and 21x16 bind sarong grid.
  auto cat_ptr = std::make_shared<const core::Bytes>(*cat_bytes);
  const core::Model mv = core::LoadModel("vco_sk_c", *tpr_bytes, cat_ptr);
  const core::ChannelMap cm = core::ChannelMapOf(mv);
  const auto& c2 = cm.out;
  for (int64_t b : {0, 2, 3, 6, 7, 9, 12, 13}) {
    (void)mv.joint.At(c2.At(0x9000 + b));
  }
  const Vec3 H_v = mv.joint.At(c2.At(0x9000 + 2));
  const Vec3 tb13 = Sub(mv.joint.At(c2.At(0x9000 + 13)), H_v);

  const auto writes = HelenaG1Writes(mc_in, C);
  uint32_t map_decl = kHelenaMapDecl;
  {
    std::set<uint32_t> written_decls;
    for (const auto& [nid, ws] : writes) {
      (void)nid;
      for (const auto& [k, boff] : ws) {
        (void)boff;
        written_decls.insert(k);
      }
    }
    Assert(written_decls.size() == 1u, "sarong helena: GRID_WRITE must target one decl");
    map_decl = *written_decls.begin();
    Assert(map_decl >= 2u, "sarong helena: sarong decl must be >= 2");
  }
  const auto [P_sar, sar_stride] = HelenaDeclPositions(mv, kHelenaSheetObj, map_decl, H_v);
  const SarongGrid G = HelenaExtractStrands(mc_in, C, P_sar, writes, map_decl, sar_stride);

  // 3. Measure un-tucked pelvis + covered bikini bottom (obj 5 decl 0 + decls 1..map_decl-1 non-sarong-tex, non-knot).
  const auto d2_sub = HelenaSubmeshVerts(mv, kHelenaSheetObj, map_decl);
  Assert(!d2_sub.empty(), "sarong helena: sarong decl has no submeshes");
  const int64_t decl2_tex = d2_sub[0].tex_id;
  const auto [P_pel, pel_stride] = HelenaDeclPositions(mv, kHelenaSheetObj, 0, H_v);
  (void)pel_stride;
  struct BikiniDeclData {
    uint32_t decl_idx = 0;
    std::vector<Vec3> pos;
    uint32_t stride = 0;
    std::set<uint32_t> bik_vs;
  };
  std::vector<BikiniDeclData> bik_decls;
  for (uint32_t bd = 1; bd < map_decl; ++bd) {
    auto [P_bd, bd_stride] = HelenaDeclPositions(mv, kHelenaSheetObj, bd, H_v);
    std::set<uint32_t> vs;
    for (const SubmeshEntry& sub : HelenaSubmeshVerts(mv, kHelenaSheetObj, bd)) {
      if (sub.tex_id == decl2_tex) continue;
      Assert(!sub.verts.empty(), "sarong helena: empty bikini submesh");
      double z_min = 0.0;
      bool first = true;
      for (uint32_t v : sub.verts) {
        Assert(v < P_bd.size(), "sarong helena: submesh vertex index out of bounds");
        if (first || P_bd[v][2] < z_min) {
          z_min = P_bd[v][2];
          first = false;
        }
      }
      if (z_min > 0.04) continue;  // front knot
      vs.insert(sub.verts.begin(), sub.verts.end());
    }
    bik_decls.push_back(BikiniDeclData{bd, std::move(P_bd), bd_stride, std::move(vs)});
  }

  bool has_hip_z = false;
  double hip_z_min = 0.0;
  for (const Vec3& pt : P_pel) {
    if (pt[1] <= 0.02 && (!has_hip_z || pt[2] < hip_z_min)) {
      hip_z_min = pt[2];
      has_hip_z = true;
    }
  }
  for (const BikiniDeclData& bdd : bik_decls) {
    for (uint32_t v : bdd.bik_vs) {
      const Vec3& pt = bdd.pos[v];
      if (pt[1] <= 0.02 && (!has_hip_z || pt[2] < hip_z_min)) {
        hip_z_min = pt[2];
        has_hip_z = true;
      }
    }
  }
  Assert(has_hip_z, "sarong helena: no pelvis/bikini vertices with y <= 0.02");

  constexpr double kHipZBackMargin = 0.016;
  constexpr double kHipFrontCap = 0.090;
  constexpr double kRxHip = 0.136;
  constexpr double kRyHip = 0.132;
  constexpr double kCyHip = -0.015;
  constexpr double kBridgeR = 0.102;
  constexpr double kThighR = 0.100;
  constexpr double kMidThighR = 0.102;
  constexpr double kHipSphereR = 0.095;
  constexpr double kKneeR = 0.098;
  constexpr double kShinR = 0.082;

  const double z_back_target = hip_z_min - kHipZBackMargin;
  const double cz_hip = 0.5 * (z_back_target + kHipFrontCap);
  const double rz_hip = 0.5 * (kHipFrontCap - z_back_target);

  // 4. Bind-fit shin/calf centerline from bone-13 (R-shin, x < 0) calf vertices y in [-0.25, -0.05].
  bool has_calf = false;
  double calf_xmin = 0.0, calf_xmax = 0.0, calf_zmin = 0.0, calf_zmax = 0.0;
  const size_t max_oi = std::min<size_t>(mv.geo.size(), 35u);
  for (size_t oi = 0; oi < max_oi; ++oi) {
    for (size_t di = 0; di < mv.geo[oi].decls.size(); ++di) {
      const auto [P, st] = HelenaDeclPositions(mv, oi, di, H_v);
      (void)st;
      if (P.empty()) continue;
      double xmax = P[0][0], ymin = P[0][1], ymax = P[0][1];
      for (size_t i = 1; i < P.size(); ++i) {
        if (P[i][0] > xmax) xmax = P[i][0];
        if (P[i][1] < ymin) ymin = P[i][1];
        if (P[i][1] > ymax) ymax = P[i][1];
      }
      if (xmax < -0.002 && ymin < -0.45 && ymax > -0.80) {
        for (const Vec3& pt : P) {
          const Vec3 pl = Sub(pt, tb13);
          if (pl[1] <= -0.05 && pl[1] >= -0.25) {
            if (!has_calf) {
              calf_xmin = calf_xmax = pl[0];
              calf_zmin = calf_zmax = pl[2];
              has_calf = true;
            } else {
              if (pl[0] < calf_xmin) calf_xmin = pl[0];
              if (pl[0] > calf_xmax) calf_xmax = pl[0];
              if (pl[2] < calf_zmin) calf_zmin = pl[2];
              if (pl[2] > calf_zmax) calf_zmax = pl[2];
            }
          }
        }
      }
    }
  }
  const double shin_cx_r = has_calf ? 0.5 * (calf_xmin + calf_xmax) : -0.003;
  const double shin_cz = has_calf ? 0.5 * (calf_zmin + calf_zmax) : -0.028;

  // 5. Patch the 18-shape MULTI_CLOTH collider chain in a working copy of mc_tail.
  Blob mc_out(mc_in.begin(), mc_in.end());
  for (size_t idx = 0; idx < recs.size(); ++idx) {
    const int64_t off = static_cast<int64_t>(recs[idx].off);
    if (idx == 0) {
      PutF(mc_out, off + 0x3C, 0.45);
    } else if (idx == 2 || idx == 3) {
      const double sx = (idx == 2) ? 0.035 : -0.035;
      PutF3(mc_out, off + 0x30, Vec3{sx, kCyHip, cz_hip});
      PutF3(mc_out, off + 0x40, Vec3{kRxHip, kRyHip, rz_hip});
    } else if (idx == 4 || idx == 11) {
      const double sx = (idx == 4) ? -0.015 : 0.015;
      PutF3(mc_out, off + 0x30, Vec3{sx, -0.360, -0.100});
      PutF3(mc_out, off + 0x40, Vec3{0.400, 0.800, 0.700});
    } else if (idx == 5 || idx == 12) {
      const double sx = (idx == 5) ? 1.0 : -1.0;
      PutF3(mc_out, off + 0x30, Vec3{-0.002 * sx, -0.195, -0.004});
      PutF3(mc_out, off + 0x50, Vec3{0.075 * sx, -0.032, -0.014});
      PutF(mc_out, off + 0x64, kBridgeR);
    } else if (idx == 6 || idx == 13) {
      const double sx = (idx == 6) ? 1.0 : -1.0;
      PutF3(mc_out, off + 0x30, Vec3{-0.002 * sx, -0.188, -0.001});
      PutF3(mc_out, off + 0x40, Vec3{-0.015 * sx, -0.212, -0.019});
      PutF(mc_out, off + 0x4C, kThighR);
    } else if (idx == 7 || idx == 14) {
      const double sx = (idx == 7) ? 1.0 : -1.0;
      PutF3(mc_out, off + 0x30, Vec3{0.075 * sx, -0.032, -0.014});
      PutF(mc_out, off + 0x3C, kHipSphereR);
    } else if (idx == 8 || idx == 15) {
      const double sx = (idx == 8) ? 1.0 : -1.0;
      PutF3(mc_out, off + 0x30, Vec3{-0.002 * sx, -0.190, -0.001});
      PutF(mc_out, off + 0x3C, kMidThighR);
    } else if (idx == 9 || idx == 16) {
      const double sx = (idx == 9) ? 1.0 : -1.0;
      PutF3(mc_out, off + 0x30, Vec3{-0.017 * sx, -0.398, -0.018});
      PutF(mc_out, off + 0x3C, kKneeR);
    } else if (idx == 10 || idx == 17) {
      const double cx = (idx == 10) ? -shin_cx_r : shin_cx_r;
      const double vx = (idx == 10) ? -0.004 : 0.004;
      PutF3(mc_out, off + 0x30, Vec3{cx, -0.020, shin_cz});
      PutF3(mc_out, off + 0x40, Vec3{vx, -0.520, -0.006});
      PutF(mc_out, off + 0x4C, kShinR);
    }
  }

  // 6. Smoothly tuck covered back/side bikini bottom vertices beneath the 21x16 bind sarong grid (min_gap = 0.006 m).
  Assert(mv.x.hs.has_value(), "sarong helena: XPR header size missing");
  const auto f3_dt = tpr::DtByName("F3");
  Assert(f3_dt.has_value(), "sarong helena: F3 data type missing");

  std::array<double, kHelenaCols> col_az{};
  double g_top_max = G[0][0][1];
  double g_row7_min = G[0][7][1];
  for (size_t c = 0; c < kHelenaCols; ++c) {
    col_az[c] = HelenaCwAz(G[c][3]);
    Assert(std::isfinite(col_az[c]), "sarong helena: non-finite column azimuth");
    if (G[c][0][1] > g_top_max) g_top_max = G[c][0][1];
    if (G[c][7][1] < g_row7_min) g_row7_min = G[c][7][1];
  }
  Assert(std::is_sorted(col_az.begin(), col_az.end()), "sarong helena: column azimuths are not sorted");

  constexpr double kMinGap = 0.006;
  Blob tpr_out = *tpr_bytes;
  for (const BikiniDeclData& bdd : bik_decls) {
    if (bdd.bik_vs.empty()) continue;
    const tpr::Decl& dc1 = mv.geo[kHelenaSheetObj].decls[bdd.decl_idx];
    bool pos_f3_at_0 = false;
    for (const tpr::DeclElem& e : dc1.elems) {
      if (e.a == 0 && e.e == 0 && e.f == 0) {
        pos_f3_at_0 = (e.b == 0 && e.c == *f3_dt);
        break;
      }
    }
    Assert(pos_f3_at_0, "sarong helena: bikini decl position must be F3 at offset 0");
    const uint32_t vb1_idx = dc1.Vb();
    Assert(vb1_idx < mv.vbs.size(), "sarong helena: bikini decl VBUF index out of bounds");
    const auto [vbase, vb1_size] = tpr::BufSpan(mv.vbs[vb1_idx]);
    (void)vb1_size;
    const int64_t vo0 = 12 + static_cast<int64_t>(*mv.x.hs) + static_cast<int64_t>(vbase);
    for (uint32_t vi : bdd.bik_vs) {
      const Vec3& pt = bdd.pos[vi];
      const double a = HelenaCwAz(pt);
      const double y = pt[1];
      const double r = num::Hypot2(pt[0], pt[2]);
      if (!std::isfinite(a) || !std::isfinite(y) || !std::isfinite(r) || a < 28.0 || a > 332.0 || r < 1e-4) continue;
      if (y > g_top_max || y < g_row7_min) continue;
      const int c1_raw = static_cast<int>(std::lower_bound(col_az.begin(), col_az.end(), a) - col_az.begin());
      const int c0 = std::max(0, std::min(static_cast<int>(kHelenaCols) - 2, c1_raw - 1));
      const int c1 = c0 + 1;
      const double tc_raw = (a - col_az[static_cast<size_t>(c0)]) /
                            std::max(col_az[static_cast<size_t>(c1)] - col_az[static_cast<size_t>(c0)], 1e-6);
      const double tc = (tc_raw <= 0.0) ? 0.0 : ((tc_raw >= 1.0) ? 1.0 : tc_raw);
      std::array<Vec3, kHelenaRows> col_pts{};
      std::array<double, kHelenaRows> neg_col_y{};
      for (size_t ri = 0; ri < kHelenaRows; ++ri) {
        for (int k = 0; k < 3; ++k) {
          col_pts[ri][k] = (1.0 - tc) * G[static_cast<size_t>(c0)][ri][k] + tc * G[static_cast<size_t>(c1)][ri][k];
        }
        neg_col_y[ri] = -col_pts[ri][1];
        Assert(std::isfinite(neg_col_y[ri]), "sarong helena: non-finite column row height");
      }
      Assert(std::is_sorted(neg_col_y.begin(), neg_col_y.end()), "sarong helena: column row heights are not monotonic");
      if (y > col_pts[0][1] || y < col_pts[kHelenaRows - 1][1]) continue;
      const int r1_raw = static_cast<int>(std::lower_bound(neg_col_y.begin(), neg_col_y.end(), -y) - neg_col_y.begin());
      const int r0 = std::max(0, std::min(static_cast<int>(kHelenaRows) - 2, r1_raw - 1));
      const int r1 = r0 + 1;
      const double tr_raw = (col_pts[static_cast<size_t>(r0)][1] - y) /
                            std::max(col_pts[static_cast<size_t>(r0)][1] - col_pts[static_cast<size_t>(r1)][1], 1e-6);
      const double tr = (tr_raw <= 0.0) ? 0.0 : ((tr_raw >= 1.0) ? 1.0 : tr_raw);
      Vec3 sp{};
      for (int k = 0; k < 3; ++k) {
        sp[k] = (1.0 - tr) * col_pts[static_cast<size_t>(r0)][k] + tr * col_pts[static_cast<size_t>(r1)][k];
      }
      const double sr = num::Hypot2(sp[0], sp[2]);
      const double gap = sr - r;
      if (gap < kMinGap) {
        const double target_r = std::max(0.01, sr - kMinGap);
        const double scale = target_r / r;
        const Vec3 world_p{pt[0] * scale + H_v[0], pt[1] + H_v[1], pt[2] * scale + H_v[2]};
        const int64_t pos_off = vo0 + static_cast<int64_t>(vi) * static_cast<int64_t>(bdd.stride);
        PutF3(tpr_out, pos_off, world_p);
      }
    }
  }

  // Commit both patched buffers atomically.
  std::copy(mc_out.begin(), mc_out.end(), cat_bytes->begin() + static_cast<ptrdiff_t>(mc_off));
  *tpr_bytes = std::move(tpr_out);
}

}  // namespace doa4::suitconv::sarong
