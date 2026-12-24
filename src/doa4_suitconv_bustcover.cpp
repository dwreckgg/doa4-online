// Suit converter (X041 Stage 1): B2/B3 bust cover (bust_cover.py:15-262 port, Task 5).
// Numeric sites follow CENSUS.md Table 2 verbatim (B3-set, B3-01..B3-06, B2-01..B2-14).
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_bustcover.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_cloth.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sort.h"

namespace doa4::suitconv::bustcover {

using core::Fail;
using core::Vec3;

namespace {

using Key3 = std::array<int64_t, 3>;
using EdgeKey = std::pair<Key3, Key3>;

// Constants from bust_cover.py:26,30,136.
constexpr bool kUnflip = true;
constexpr double kWeld = 0.0005;
constexpr int kUnflipIters = 60;
constexpr int kUnflipMaxRings = 3;
constexpr double kReach = 0.015;
constexpr double kClose = 0.006;
constexpr double kBlend = 0.01;
constexpr double kClearance = 0.002;

// bust_cover.py:40,156 (census B3-01, B2-03): tuple(int(round(c / weld)) for c in v)
Key3 WeldKey(const Vec3& v, double weld) {
  return Key3{static_cast<int64_t>(num::RoundHalfEven(v[0] / weld)),
              static_cast<int64_t>(num::RoundHalfEven(v[1] / weld)),
              static_cast<int64_t>(num::RoundHalfEven(v[2] / weld))};
}

Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

// Plain IEEE-754 double cross product (no FMA; census B3-02, B3-03).
Vec3 Cross(const Vec3& u, const Vec3& v) {
  return Vec3{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
}

// 1-D (3,) @ (3,) via OpenBLAS ddot (census B2-01).
double Dot3Fused(const Vec3& u, const Vec3& v) { return num::NpDotFused(u.data(), v.data(), 3); }

// 1-D np.linalg.norm(v) = sqrt(v.dot(v)) (census B2-07, B2-13).
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }

// ((a - b) ** 2).sum(1) for one row (census B2-05, B2-06).
double SqDist(const Vec3& a, const Vec3& b) {
  const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  const double sq[3] = {dx * dx, dy * dy, dz * dz};
  return num::NpSumLastAxis(std::span<const double>(sq, 3));
}

// bust_cover.py:15-23: _tris(p, strip_tris)
std::vector<std::array<uint16_t, 3>> PartTris(const core::Part& p) {
  std::vector<std::array<uint16_t, 3>> out;
  if (p.meshes.empty() || p.icount == 0) return out;
  if (p.ib.size() != static_cast<size_t>(p.icount) * 2)
    Fail("struct.error: unpack requires a buffer of " + std::to_string(static_cast<size_t>(p.icount) * 2) + " bytes");
  const std::vector<uint16_t> idx = be::Reader(std::span<const uint8_t>(p.ib.data(), p.ib.size())).U16s(0, p.icount);
  for (const core::Bytes& m : p.meshes) {
    const uint32_t st = core::U32(m, 0x10);
    const uint32_t cnt = core::U32(m, 0x14);
    const size_t lo = std::min<size_t>(st, idx.size());
    const size_t hi = std::min<size_t>(static_cast<uint64_t>(st) + cnt, idx.size());
    const auto strip = core::StripTris(std::span<const uint16_t>(idx.data() + lo, hi - lo));
    for (const auto& t : strip) {
      for (uint16_t vi : t)
        if (vi >= p.verts.size()) Fail("IndexError: triangle vertex index out of range");
      out.push_back(t);
    }
  }
  return out;
}

// bust_cover.py:30-102: unflip (rule B3) with scales=(1.0,), weld=0.0005, iters=60, max_rings=3, poses_to_fix=(0,).
void Unflip(core::Part& p) {
  const size_t nv = p.verts.size();
  const auto tris = PartTris(p);
  if (tris.empty()) return;

  std::vector<Vec3> p0(nv);
  std::vector<Key3> node_of(nv);
  std::map<Key3, std::vector<size_t>> members;
  for (size_t j = 0; j < nv; ++j) {
    p0[j] = p.verts[j].pos;
    node_of[j] = WeldKey(p0[j], kWeld);  // B3-01
    members[node_of[j]].push_back(j);
  }

  // Build nbr insertion sequences in triangle and edge order, then freeze each to CPython 3.12 set order (B3-set).
  std::map<Key3, std::vector<Key3>> nbr_raw;
  for (const auto& t : tris) {
    const std::pair<uint16_t, uint16_t> edges[3] = {{t[0], t[1]}, {t[1], t[2]}, {t[2], t[0]}};
    for (const auto& [x, y] : edges) {
      const Key3& kx = node_of[x];
      const Key3& ky = node_of[y];
      if (kx != ky) {
        nbr_raw[kx].push_back(ky);
        nbr_raw[ky].push_back(kx);
      }
    }
  }
  std::map<Key3, std::vector<Key3>> nbr;
  for (const auto& [k, seq] : nbr_raw) nbr[k] = num::PySetOrderTuple3(seq);

  std::set<Key3> held;
  if (p.border) {
    for (int64_t j : *p.border)
      if (j >= 0 && static_cast<size_t>(j) < nv) held.insert(node_of[static_cast<size_t>(j)]);
  }

  // B3-02: n0 = np.cross(P0[tris[:, 1]] - P0[tris[:, 0]], P0[tris[:, 2]] - P0[tris[:, 0]])
  const size_t nt = tris.size();
  std::vector<Vec3> n0(nt);
  for (size_t ti = 0; ti < nt; ++ti)
    n0[ti] = Cross(Sub(p0[tris[ti][1]], p0[tris[ti][0]]), Sub(p0[tris[ti][2]], p0[tris[ti][0]]));

  // flips(off) for scales = (1.0,): returns (count, bad in CPython 3.12 set order).
  constexpr double kScales[] = {1.0};
  auto flips = [&](const std::vector<Vec3>& off) -> std::pair<size_t, std::vector<int64_t>> {
    size_t n = 0;
    std::vector<int64_t> bad_inserts;
    std::vector<Vec3> p1(nv);
    for (double s : kScales) {
      // B3-03: P1 = P0 + s * off
      for (size_t j = 0; j < nv; ++j)
        p1[j] = Vec3{p0[j][0] + s * off[j][0], p0[j][1] + s * off[j][1], p0[j][2] + s * off[j][2]};
      std::vector<int64_t> f;
      for (size_t ti = 0; ti < nt; ++ti) {
        const Vec3 n1 = Cross(Sub(p1[tris[ti][1]], p1[tris[ti][0]]), Sub(p1[tris[ti][2]], p1[tris[ti][0]]));
        const double prod[3] = {n0[ti][0] * n1[0], n0[ti][1] * n1[1], n0[ti][2] * n1[2]};
        // B3-04: (n0 * n1).sum(1) < 0
        if (num::NpSumLastAxis(std::span<const double>(prod, 3)) < 0.0) f.push_back(static_cast<int64_t>(ti));
      }
      n += f.size();
      if (std::size(kScales) == 1) {
        return {n, cloth::PySetOrder(f)};
      }
      const auto f_set = cloth::PySetOrder(f);
      bad_inserts.insert(bad_inserts.end(), f_set.begin(), f_set.end());
    }
    return {n, cloth::PySetOrder(bad_inserts)};
  };

  // poses_to_fix = (0,): only down pose (p.bust->first) is smoothed; up pose (p.bust->second) stays untouched.
  std::vector<Vec3>& off = p.bust->first;
  if (off.size() != nv) Fail("IndexError: bust down offsets size mismatch in unflip");

  std::map<Key3, Vec3> node_off;
  for (const auto& [k, js] : members) node_off[k] = off[js[0]];

  auto write = [&]() {
    for (const auto& [k, js] : members) {
      const Vec3& v = node_off.at(k);
      for (size_t j : js) off[j] = v;
    }
  };

  int rings = 0;
  std::optional<size_t> last;
  for (int iter = 0; iter < kUnflipIters; ++iter) {
    const auto [n, bad] = flips(off);
    if (n == 0) break;
    if (last && n >= *last) {
      if (rings >= kUnflipMaxRings) break;
      ++rings;
    }
    last = n;

    // B3-set: region = {node_of[int(v)] for f in bad for v in tris[f]}
    std::vector<Key3> reg_inserts;
    reg_inserts.reserve(bad.size() * 3);
    for (int64_t fi : bad)
      for (uint16_t v : tris[static_cast<size_t>(fi)]) reg_inserts.push_back(node_of[v]);
    std::vector<Key3> region = num::PySetOrderTuple3(reg_inserts);

    for (int r = 0; r < rings; ++r) {
      std::vector<Key3> add_inserts;
      for (const Key3& k : region) {
        const auto it = nbr.find(k);
        if (it != nbr.end()) add_inserts.insert(add_inserts.end(), it->second.begin(), it->second.end());
      }
      const std::vector<Key3> add_order = num::PySetOrderTuple3(add_inserts);
      reg_inserts.insert(reg_inserts.end(), add_order.begin(), add_order.end());
      region = num::PySetOrderTuple3(reg_inserts);
    }

    // Gauss-Seidel in-place update in CPython 3.12 set iteration order (B3-set, B3-05, B3-06).
    std::vector<double> rows;
    for (const Key3& k : region) {
      if (held.count(k)) continue;
      const auto it = nbr.find(k);
      if (it == nbr.end() || it->second.empty()) continue;
      rows.clear();
      rows.reserve(it->second.size() * 3);
      for (const Key3& q : it->second) {
        const Vec3& v = node_off.at(q);
        rows.push_back(v[0]);
        rows.push_back(v[1]);
        rows.push_back(v[2]);
      }
      Vec3 mean{};
      num::NpMeanAxis0(std::span<const double>(rows.data(), rows.size()), 3, std::span<double>(mean.data(), 3));
      Vec3& cur = node_off.at(k);
      for (int c = 0; c < 3; ++c) cur[c] = 0.5 * cur[c] + 0.5 * mean[c];
    }
    write();
  }
}

}  // namespace

// bust_cover.py:105-133 (census B2-01, B2-02)
std::pair<Vec3, Vec3> ClosestOnTri(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
  const Vec3 ab = Sub(b, a), ac = Sub(c, a), ap = Sub(p, a);
  const double d1 = Dot3Fused(ab, ap), d2 = Dot3Fused(ac, ap);
  if (d1 <= 0.0 && d2 <= 0.0) return {a, Vec3{1.0, 0.0, 0.0}};

  const Vec3 bp = Sub(p, b);
  const double d3 = Dot3Fused(ab, bp), d4 = Dot3Fused(ac, bp);
  if (d3 >= 0.0 && d4 <= d3) return {b, Vec3{0.0, 1.0, 0.0}};

  const double vc = d1 * d4 - d3 * d2;
  if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
    const double v = d1 / (d1 - d3);
    return {Vec3{a[0] + v * ab[0], a[1] + v * ab[1], a[2] + v * ab[2]}, Vec3{1.0 - v, v, 0.0}};
  }

  const Vec3 cp = Sub(p, c);
  const double d5 = Dot3Fused(ab, cp), d6 = Dot3Fused(ac, cp);
  if (d6 >= 0.0 && d5 <= d6) return {c, Vec3{0.0, 0.0, 1.0}};

  const double vb = d5 * d2 - d1 * d6;
  if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
    const double w = d2 / (d2 - d6);
    return {Vec3{a[0] + w * ac[0], a[1] + w * ac[1], a[2] + w * ac[2]}, Vec3{1.0 - w, 0.0, w}};
  }

  const double va = d3 * d6 - d5 * d4;
  if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
    const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
    return {Vec3{b[0] + w * (c[0] - b[0]), b[1] + w * (c[1] - b[1]), b[2] + w * (c[2] - b[2])},
            Vec3{0.0, 1.0 - w, w}};
  }

  const double den = 1.0 / (va + vb + vc);
  const double v = vb * den, w = vc * den;
  return {Vec3{(a[0] + ab[0] * v) + ac[0] * w, (a[1] + ab[1] * v) + ac[1] * w, (a[2] + ab[2] * v) + ac[2] * w},
          Vec3{(1.0 - v) - w, v, w}};
}

// bust_cover.py:136-262
void FollowTop(std::vector<std::optional<core::Object>>& objects, int64_t chest, const core::Model& suit) {
  if (chest < 0 || chest >= static_cast<int64_t>(objects.size())) Fail("IndexError: chest object out of range");
  if (!objects[static_cast<size_t>(chest)]) Fail("TypeError: 'NoneType' object is not subscriptable");

  std::vector<core::Part*> tops;
  std::vector<core::Part*> skins;
  for (core::Part* p : objects[static_cast<size_t>(chest)]->ps) {
    if (!p->bust) continue;
    if (p->bust->first.size() != p->verts.size() || p->bust->second.size() != p->verts.size())
      Fail("IndexError: bust offsets size mismatch");
    if (p->model == &suit) {
      tops.push_back(p);
    } else if (!p->native) {
      skins.push_back(p);
    }
  }
  if (tops.empty() || skins.empty()) return;

  if (kUnflip) {
    for (core::Part* t : tops) Unflip(*t);
  }

  std::vector<core::Part*> others;
  for (const auto& ob : objects) {
    if (!ob) continue;
    for (core::Part* p : ob->ps) {
      if (p->model == &suit && !p->native && std::find(tops.begin(), tops.end(), p) == tops.end()) {
        others.push_back(p);
      }
    }
  }

  // Assemble cover vertex positions and down/up bust offsets (zeros for still suit pieces).
  std::vector<Vec3> pts, dn, up, other_pts;
  for (const core::Part* p : tops) {
    for (const core::Vert& v : p->verts) pts.push_back(v.pos);
    dn.insert(dn.end(), p->bust->first.begin(), p->bust->first.end());
    up.insert(up.end(), p->bust->second.begin(), p->bust->second.end());
  }
  for (const core::Part* p : others) {
    for (const core::Vert& v : p->verts) {
      pts.push_back(v.pos);
      other_pts.push_back(v.pos);
      dn.push_back(Vec3{0.0, 0.0, 0.0});
      up.push_back(Vec3{0.0, 0.0, 0.0});
    }
  }

  // Count welded boundary edges of the moving tops (bust_cover.py:157-163).
  std::map<EdgeKey, int> ecount;
  for (const core::Part* p : tops) {
    for (const auto& tri : PartTris(*p)) {
      const Key3 ka = WeldKey(p->verts[tri[0]].pos, kWeld);
      const Key3 kb = WeldKey(p->verts[tri[1]].pos, kWeld);
      const Key3 kc = WeldKey(p->verts[tri[2]].pos, kWeld);
      const std::pair<Key3, Key3> edges[3] = {{ka, kb}, {kb, kc}, {kc, ka}};
      for (const auto& [x, y] : edges) {
        if (x != y) ecount[{std::min(x, y), std::max(x, y)}] += 1;
      }
    }
  }

  // Global triangle list T over tops + others (bust_cover.py:192-197).
  std::vector<std::array<size_t, 3>> tris_all;
  size_t v_off = 0;
  for (const core::Part* p : tops) {
    for (const auto& tri : PartTris(*p)) tris_all.push_back({tri[0] + v_off, tri[1] + v_off, tri[2] + v_off});
    v_off += p->verts.size();
  }
  for (const core::Part* p : others) {
    for (const auto& tri : PartTris(*p)) tris_all.push_back({tri[0] + v_off, tri[1] + v_off, tri[2] + v_off});
    v_off += p->verts.size();
  }

  // B2-04: tri_c = pts[T].mean(1)
  std::vector<Vec3> tri_c(tris_all.size());
  for (size_t ti = 0; ti < tris_all.size(); ++ti) {
    const Vec3& va = pts[tris_all[ti][0]];
    const Vec3& vb = pts[tris_all[ti][1]];
    const Vec3& vc = pts[tris_all[ti][2]];
    const double rows[9] = {va[0], va[1], va[2], vb[0], vb[1], vb[2], vc[0], vc[1], vc[2]};
    num::NpMeanAxis0(std::span<const double>(rows, 9), 3, std::span<double>(tri_c[ti].data(), 3));
  }

  // B2-03: kv = [key(v) for v in pts]
  std::vector<Key3> kv(pts.size());
  for (size_t i = 0; i < pts.size(); ++i) kv[i] = WeldKey(pts[i], kWeld);

  // B2-05: open_set = boundary edges whose midpoint is at least `close` from every non-bouncing suit vertex.
  std::set<EdgeKey> open_set;
  const double close2 = kClose * kClose;
  for (const auto& [e, cnt] : ecount) {
    if (cnt != 1) continue;
    const Vec3 mid{static_cast<double>(e.first[0] + e.second[0]) * kWeld / 2.0,
                   static_cast<double>(e.first[1] + e.second[1]) * kWeld / 2.0,
                   static_cast<double>(e.first[2] + e.second[2]) * kWeld / 2.0};
    bool is_open = true;
    if (!other_pts.empty()) {
      double min_d2 = SqDist(other_pts[0], mid);
      for (size_t oi = 1; oi < other_pts.size(); ++oi) {
        const double d2 = SqDist(other_pts[oi], mid);
        if (std::isnan(d2)) {
          min_d2 = d2;
          break;
        }
        if (d2 < min_d2) min_d2 = d2;
      }
      is_open = (min_d2 >= close2);
    }
    if (is_open) open_set.insert(e);
  }

  const double near_r2 = (kReach + 0.04) * (kReach + 0.04);

  struct ClosestHit {
    double d = 0.0;
    size_t t = 0;
    Vec3 bc{};
  };
  auto closest = [&](const Vec3& x) -> std::optional<ClosestHit> {
    std::optional<ClosestHit> best;
    for (size_t t = 0; t < tris_all.size(); ++t) {
      // B2-06: ((tri_c - x) ** 2).sum(1) < (reach + 0.04) ** 2
      if (!(SqDist(tri_c[t], x) < near_r2)) continue;
      const auto& ids = tris_all[t];
      const auto [q, bc] = ClosestOnTri(x, pts[ids[0]], pts[ids[1]], pts[ids[2]]);
      // B2-07: d = float(np.linalg.norm(x - q))
      const double d = Norm1D(Sub(x, q));
      if (!best || d < best->d) best = ClosestHit{d, t, bc};
    }
    return best;
  };

  auto smoothstep = [](double a) { return a * a * (3.0 - 2.0 * a); };  // B2-09

  for (core::Part* p : skins) {
    std::vector<Vec3> d_new = p->bust->first;
    std::vector<Vec3> u_new = p->bust->second;
    std::vector<core::Vert> new_verts = p->verts;

    for (size_t j = 0; j < p->verts.size(); ++j) {
      if (p->border && p->border->count(static_cast<int64_t>(j))) continue;
      const Vec3& x = p->verts[j].pos;
      const std::optional<ClosestHit> cb = closest(x);
      if (!cb || cb->d >= kReach) continue;

      const auto& ids = tris_all[cb->t];
      const Vec3& bc = cb->bc;
      double k = 1.0;
      const double min_bc = std::min({bc[0], bc[1], bc[2]});
      if (min_bc < 1e-5) {
        // B2-08: zero_at = int(np.argmin(bc))
        const int64_t zero_at = num::NpArgmin(std::span<const double>(bc.data(), 3));
        const Key3& e_a = kv[ids[static_cast<size_t>((zero_at + 1) % 3)]];
        const Key3& e_b = kv[ids[static_cast<size_t>((zero_at + 2) % 3)]];
        if (open_set.count({std::min(e_a, e_b), std::max(e_a, e_b)})) {
          // B2-09: k = step(max(0.0, 1.0 - d / blend))
          const double arg = 1.0 - cb->d / kBlend;
          k = smoothstep(arg > 0.0 ? arg : 0.0);
        }
      }
      if (k <= 0.0) continue;

      // B2-10: td, tu = (dn[ids] * bc[:, None]).sum(0)
      double md[9], mu[9];
      for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
          md[3 * r + c] = dn[ids[static_cast<size_t>(r)]][c] * bc[r];
          mu[3 * r + c] = up[ids[static_cast<size_t>(r)]][c] * bc[r];
        }
      }
      Vec3 td{}, tu{};
      num::NpSumAxis0(std::span<const double>(md, 9), 3, std::span<double>(td.data(), 3));
      num::NpSumAxis0(std::span<const double>(mu, 9), 3, std::span<double>(tu.data(), 3));

      // B2-11: k * td[c] + (1 - k) * p.bust[t][j][c]
      for (int c = 0; c < 3; ++c) {
        d_new[j][c] = k * td[c] + (1.0 - k) * p->bust->first[j][c];
        u_new[j][c] = k * tu[c] + (1.0 - k) * p->bust->second[j][c];
      }

      if (k >= 1.0 && kClearance > 0.0) {
        // B2-12: q = (pts[ids] * bc[:, None]).sum(0)
        double mp[9];
        for (int r = 0; r < 3; ++r)
          for (int c = 0; c < 3; ++c) mp[3 * r + c] = pts[ids[static_cast<size_t>(r)]][c] * bc[r];
        Vec3 q{};
        num::NpSumAxis0(std::span<const double>(mp, 9), 3, std::span<double>(q.data(), 3));
        const Vec3 v = Sub(x, q);
        // B2-13: nv = float(np.linalg.norm(v))
        const double nv = Norm1D(v);
        if (nv > 1e-6) {
          // B2-14: x + v / nv * clearance
          for (int c = 0; c < 3; ++c) new_verts[j].pos[c] = x[c] + (v[c] / nv) * kClearance;
        }
      }
    }

    p->bust->first = std::move(d_new);
    p->bust->second = std::move(u_new);
    p->verts = std::move(new_verts);
  }
}

}  // namespace doa4::suitconv::bustcover
