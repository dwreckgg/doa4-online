// Suit converter (X042 Stage 2): Ayane COS. 9 (vay_sk_d c0, as1_v2) retail kind-2 sheet builder.
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_ayanesheet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sheet.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::suitconv::ayanesheet {

namespace {

using sheet::Vec3;

constexpr int kSheetBone = 2;
constexpr int kSheetObj = 3;
constexpr int kMapDecl = 1;
constexpr uint32_t kMapStride = 60;
constexpr size_t kSpareRows = 1;
constexpr double kFreeTopY = 0.003;
constexpr double kRingGap = 0.004;
constexpr double kV5Tol = 1e-6;
constexpr double kRowTie = 0.02;
constexpr double kNodeMargin = 0.001;
constexpr double kFitInset = 0.0002;
constexpr double kBound = 0.15;
constexpr double kD5Hinge = 0.0045;
constexpr double kTieMargin = 50e-6;
constexpr double kGateMargin = 0.005;
constexpr double kGateSlack = 1e-9;
constexpr double kEdgeD7 = 0.0062;
constexpr double kThighTight = 0.0062;
constexpr double kFloorAz = 65.0;
constexpr double kMustWeight = 10.0;
constexpr double kTightWeight = 1.0;
constexpr int kResetPasses = 10;
constexpr double kPi = 3.141592653589793;  // exact IEEE-754 numpy.pi

constexpr std::array<std::array<int, 3>, 2> kThighs = {{{2, 6, 13}, {3, 12, 27}}};
constexpr std::array<int, 2> kThighSkinObjs = {13, 27};
constexpr std::array<std::pair<int, int>, 5> kUnder = {{{3, 0}, {3, 2}, {13, 0}, {27, 0}, {31, 0}}};
constexpr std::array<std::pair<int, int>, 3> kFloorPieces = {{{3, 0}, {3, 2}, {31, 0}}};

constexpr double kNaN() { return std::numeric_limits<double>::quiet_NaN(); }
constexpr double kInf() { return std::numeric_limits<double>::infinity(); }

// NumPy-style NaN-propagating min/max/hinge reductions.
double NpMin2(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return kNaN();
  return (b < a) ? b : a;
}
double NpMax2(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return kNaN();
  return (b > a) ? b : a;
}
double Hinge0(double x) { return std::isnan(x) ? kNaN() : (x > 0.0 ? x : 0.0); }
bool IsFiniteVec3(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

Vec3 Add(const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
  return Vec3{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }
double NormRow3(const Vec3& v) {
  const double sq[3] = {v[0] * v[0], v[1] * v[1], v[2] * v[2]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 3)));
}
double AzDeg(const Vec3& p) { return num::NpDegrees(num::Atan2(p[0], p[2])); }
double AzimuthWrap(const Vec3& p) {
  const double a = AzDeg(p);
  return (a >= 180.0) ? (a - 360.0) : a;
}

Vec3 JointOf(const core::Model& m, int bone) {
  const auto cm = core::ChannelMapOf(m);
  const int64_t* nid = cm.out.Find(0x9000 + static_cast<int64_t>(bone));
  if (!nid) throw ConvertError("ayanesheet: bone channel missing");
  const Vec3* j = m.joint.Find(*nid);
  if (!j) throw ConvertError("ayanesheet: bone joint missing");
  return *j;
}

const sheet::BoneFrame& RequireFrame(const std::map<int, sheet::BoneFrame>& frames, int bone) {
  const auto it = frames.find(bone);
  if (it == frames.end()) throw ConvertError("ayanesheet: missing bone frame");
  return it->second;
}

bool IsIdentityRot(const std::array<Vec3, 3>& rot) {
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c)
      if (rot[r][c] != (r == c ? 1.0 : 0.0)) return false;
  return true;
}

double FastPointStandoffId(std::span<const sheet::Shape> shapes, std::span<const Vec3> origins, const Vec3& p) {
  double best = 0.0;
  for (size_t i = 0; i < shapes.size(); ++i) {
    const double sd = sheet::ShapeSd(shapes[i].kind, shapes[i].params, Sub(p, origins[i]));
    if (i == 0) {
      best = sd;
    } else if (std::isnan(best) || std::isnan(sd)) {
      best = kNaN();
    } else if (sd < best) {
      best = sd;
    }
  }
  return best;
}

std::vector<int> FreeParamsForKind(uint8_t kind) {
  if (kind == 2) return {1, 2, 3, 4, 5};
  if (kind == 4 || kind == 7) return {0, 1, 2, 3, 4, 5};
  throw ConvertError("ayanesheet: unsupported shape kind in FreeParamsForKind");
}

// Horizontal ray from (0, y, 0) along (x/r, 0, z/r), Moller-Trumbore: NaN on miss, min(t) on hit (rs.ray_hits.min()).
double RayMinHit(const Vec3& p, std::span<const std::array<Vec3, 3>> tris) {
  const double r = num::Hypot2(p[0], p[2]);
  if (r == 0.0 || std::isnan(r)) return kNaN();
  const Vec3 d{p[0] / r, 0.0, p[2] / r};
  const Vec3 o{0.0, p[1], 0.0};
  bool any = false;
  double best = 0.0;
  for (const auto& tri : tris) {
    const Vec3& A = tri[0];
    const Vec3 e1 = Sub(tri[1], A);
    const Vec3 e2 = Sub(tri[2], A);
    const Vec3 h = Cross(d, e2);
    const double ah[3] = {e1[0] * h[0], e1[1] * h[1], e1[2] * h[2]};
    const double a = num::NpSumLastAxis(std::span<const double>(ah, 3));
    if (!(std::fabs(a) > 1e-15)) continue;
    const double f = 1.0 / a;
    const Vec3 s = Sub(o, A);
    const double sh[3] = {s[0] * h[0], s[1] * h[1], s[2] * h[2]};
    const double u = f * num::NpSumLastAxis(std::span<const double>(sh, 3));
    const Vec3 q = Cross(s, e1);
    const double v = f * num::NpDotFused(q.data(), d.data(), 3);
    const double eq[3] = {e2[0] * q[0], e2[1] * q[1], e2[2] * q[2]};
    const double t = f * num::NpSumLastAxis(std::span<const double>(eq, 3));
    if (u >= 0.0 && v >= 0.0 && (u + v) <= 1.0 && t > 0.0) {
      if (!any || t < best) {
        best = t;
        any = true;
      }
    }
  }
  return any ? best : kNaN();
}

// Vertex indices of object `obj` decl `decl` referenced by the index buffers of `meshes` (ayane_sheet.mesh_vertices).
std::vector<uint32_t> MeshVertices(const core::Model& m, int obj, int decl, std::span<const int> meshes) {
  if (obj < 0 || static_cast<size_t>(obj) >= m.geo.size())
    throw ConvertError("ayanesheet: MeshVertices obj out of range");
  const auto& g = m.geo[static_cast<size_t>(obj)];
  if (decl < 0 || static_cast<size_t>(decl) >= g.decls.size())
    throw ConvertError("ayanesheet: MeshVertices decl out of range");
  const auto& dc = g.decls[static_cast<size_t>(decl)];
  const uint32_t ib_idx = dc.head[2];
  if (ib_idx >= m.ibs.size()) throw ConvertError("ayanesheet: MeshVertices ib index OOB");
  const auto [ib_base, ib_sz] = tpr::BufSpan(m.ibs[ib_idx]);
  (void)ib_sz;
  const be::Reader drd(m.x.data);
  std::set<uint32_t> vs;
  for (int mi : meshes) {
    if (mi < 0 || static_cast<size_t>(mi) >= g.meshes.size())
      throw ConvertError("ayanesheet: MeshVertices mesh index OOB");
    const auto w = tpr::MeshWords(g.meshes[static_cast<size_t>(mi)]);
    if (w.size() < 6 || w[2] != static_cast<uint32_t>(decl))
      throw ConvertError("ayanesheet: MeshVertices mesh draws wrong decl");
    const auto raw = drd.U16s(static_cast<int64_t>(ib_base) + 2ll * static_cast<int64_t>(w[4]), w[5]);
    for (uint16_t v : raw) {
      if (v != 0xFFFFu && v < dc.head[5]) vs.insert(static_cast<uint32_t>(v));
    }
  }
  return std::vector<uint32_t>(vs.begin(), vs.end());
}

// --------------------------------------------------------------------------------------------------------- Step 2
// Extract G1 MULTI_CLOTH strands, hem boundary loop, slit pairs, free vs band (ayane_sheet.py lines 64-273).

struct ExtractedStrands {
  std::vector<Vec3> node_pts;  // G1 node id -> first written vertex position (bone-2 frame)
  std::vector<std::vector<Vec3>> rows;
  std::vector<std::vector<Vec3>> offs;
  std::vector<std::vector<std::array<int, 2>>> ids;
  int slit_col = -1;
};

std::vector<std::vector<int>> BoundaryLoops(const std::vector<std::array<int, 3>>& faces) {
  std::map<std::pair<int, int>, int> count;
  for (const auto& f : faces) {
    const std::pair<int, int> es[3] = {
        {std::min(f[0], f[1]), std::max(f[0], f[1])},
        {std::min(f[1], f[2]), std::max(f[1], f[2])},
        {std::min(f[2], f[0]), std::max(f[2], f[0])},
    };
    for (const auto& e : es) ++count[e];
  }
  std::map<int, std::vector<int>> adj;
  for (const auto& [e, c] : count) {
    if (c == 1) {
      adj[e.first].push_back(e.second);
      adj[e.second].push_back(e.first);
    }
  }
  for (const auto& [n, v] : adj) {
    if (v.size() != 2) throw ConvertError("ayanesheet: boundary node has degree != 2");
  }
  std::set<int> seen;
  std::vector<std::vector<int>> loops;
  for (const auto& [s, _] : adj) {
    if (seen.count(s)) continue;
    std::vector<int> loop = {s};
    int prev = -1;
    int cur = s;
    seen.insert(s);
    while (true) {
      int next_v = -1;
      for (int v : adj.at(cur)) {
        if (v != prev && !seen.count(v)) {
          next_v = v;
          break;
        }
      }
      if (next_v < 0) break;
      prev = cur;
      cur = next_v;
      seen.insert(cur);
      loop.push_back(cur);
    }
    loops.push_back(std::move(loop));
  }
  return loops;
}

std::vector<std::pair<int, int>> SlitPairsFromPoints(const std::vector<Vec3>& pts,
                                                     const std::vector<std::array<int, 3>>& faces) {
  const auto loops = BoundaryLoops(faces);
  if (pts.empty()) throw ConvertError("ayanesheet: empty node points");
  int low = 0;
  for (int n = 1; n < static_cast<int>(pts.size()); ++n) {
    if (pts[static_cast<size_t>(n)][1] < pts[static_cast<size_t>(low)][1]) low = n;
  }
  const std::vector<int>* hem = nullptr;
  for (const auto& L : loops) {
    if (std::find(L.begin(), L.end(), low) != L.end()) {
      hem = &L;
      break;
    }
  }
  if (!hem) throw ConvertError("ayanesheet: lowest node is on no boundary loop");
  const auto& L = *hem;
  size_t apex_i = 0;
  for (size_t i = 1; i < L.size(); ++i) {
    const double yi = pts[static_cast<size_t>(L[i])][1];
    const double ya = pts[static_cast<size_t>(L[apex_i])][1];
    if (yi > ya || (yi == ya && L[i] < L[apex_i])) apex_i = i;
  }

  std::array<std::vector<int>, 2> edges;
  const int steps[2] = {1, -1};
  for (int si = 0; si < 2; ++si) {
    size_t i = apex_i;
    while (true) {
      const size_t j = (i + L.size() + static_cast<size_t>(steps[si])) % L.size();
      if (j == apex_i || !(pts[static_cast<size_t>(L[j])][1] < pts[static_cast<size_t>(L[i])][1] - kRingGap)) break;
      edges[static_cast<size_t>(si)].push_back(L[j]);
      i = j;
    }
  }
  const auto& e1 = edges[0];
  const auto& e2 = edges[1];
  if (e1.empty() || e1.size() != e2.size()) throw ConvertError("ayanesheet: slit edges from apex differ in length");
  std::vector<double> a1(e1.size()), a2(e2.size());
  for (size_t k = 0; k < e1.size(); ++k) {
    a1[k] = AzimuthWrap(pts[static_cast<size_t>(e1[k])]);
    a2[k] = AzimuthWrap(pts[static_cast<size_t>(e2[k])]);
  }
  const bool e1_gt = num::NpMean1D(a1) > num::NpMean1D(a2);
  const auto& A = e1_gt ? e1 : e2;
  const auto& B = e1_gt ? e2 : e1;
  std::vector<std::pair<int, int>> pairs;
  pairs.reserve(A.size());
  for (size_t k = 0; k < A.size(); ++k) pairs.emplace_back(A[k], B[k]);
  return pairs;
}

ExtractedStrands ExtractStrands(const sheet::G1ClothData& g1, const std::vector<Vec3>& P_decl1) {
  const size_t nn = g1.nodes.size();
  if (nn == 0) throw ConvertError("ayanesheet: G1 cloth has 0 nodes");

  // node_points: each node's point is the first vertex it writes; all writes within kV5Tol
  std::vector<Vec3> pts(nn);
  for (size_t n = 0; n < nn; ++n) {
    if (g1.writes[n].empty()) throw ConvertError("ayanesheet: G1 node writes no vertex");
    std::vector<Vec3> V;
    V.reserve(g1.writes[n].size());
    for (const auto& [k, byte_off] : g1.writes[n]) {
      if (k != kMapDecl || byte_off < 0 || (static_cast<uint32_t>(byte_off) % kMapStride) != 0u)
        throw ConvertError("ayanesheet: G1 write is not a decl-1 vertex");
      const size_t vi = static_cast<size_t>(byte_off) / kMapStride;
      if (vi >= P_decl1.size()) throw ConvertError("ayanesheet: G1 write vertex index OOB");
      if (!IsFiniteVec3(P_decl1[vi])) throw ConvertError("ayanesheet: non-finite G1 cloth vertex position");
      V.push_back(P_decl1[vi]);
    }
    double spread = 0.0;
    for (const auto& v : V) spread = NpMax2(spread, NormRow3(Sub(v, V[0])));
    if (!(spread <= kV5Tol)) throw ConvertError("ayanesheet: V5 node vertex spread exceeded tolerance");
    pts[n] = V[0];
  }

  const auto slit_pairs = SlitPairsFromPoints(pts, g1.faces);

  // assign_strands(pts, slit_pairs, kFreeTopY)
  std::vector<int> free_nodes;
  for (int n = 0; n < static_cast<int>(nn); ++n) {
    if (pts[static_cast<size_t>(n)][1] < kFreeTopY) free_nodes.push_back(n);
  }
  if (free_nodes.empty()) throw ConvertError("ayanesheet: no free cloth nodes");

  // _rings(free, pts): sort by (-y, n), split where y_a - y_b > kRingGap
  std::vector<int> order = free_nodes;
  std::sort(order.begin(), order.end(), [&](int a, int b) {
    const double ya = pts[static_cast<size_t>(a)][1];
    const double yb = pts[static_cast<size_t>(b)][1];
    if (ya != yb) return ya > yb;
    return a < b;
  });
  std::vector<std::vector<int>> raw;
  std::vector<int> cur = {order[0]};
  for (size_t i = 0; i + 1 < order.size(); ++i) {
    if (pts[static_cast<size_t>(order[i])][1] - pts[static_cast<size_t>(order[i + 1])][1] > kRingGap) {
      raw.push_back(std::move(cur));
      cur.clear();
    }
    cur.push_back(order[i + 1]);
  }
  raw.push_back(std::move(cur));

  std::vector<std::vector<int>> big;
  for (const auto& r : raw) {
    if (r.size() >= 3) big.push_back(r);
  }
  if (big.empty()) throw ConvertError("ayanesheet: no ring of >= 3 free nodes");

  std::vector<double> mean_y(big.size());
  for (size_t i = 0; i < big.size(); ++i) {
    std::vector<double> ys;
    ys.reserve(big[i].size());
    for (int n : big[i]) ys.push_back(pts[static_cast<size_t>(n)][1]);
    mean_y[i] = num::NpMean1D(ys);
  }
  for (const auto& r : raw) {
    if (r.size() >= 3) continue;
    std::vector<double> ys;
    ys.reserve(r.size());
    for (int n : r) ys.push_back(pts[static_cast<size_t>(n)][1]);
    const double my = num::NpMean1D(ys);
    size_t best_j = 0;
    double best_d = std::fabs(my - mean_y[0]);
    for (size_t i = 1; i < big.size(); ++i) {
      const double d = std::fabs(my - mean_y[i]);
      if (d < best_d) {
        best_d = d;
        best_j = i;
      }
    }
    big[best_j].insert(big[best_j].end(), r.begin(), r.end());
  }

  std::map<int, int> member;
  std::map<int, int> A_of;
  for (const auto& [a, b] : slit_pairs) {
    for (int n : {a, b}) {
      if (n < 0 || static_cast<size_t>(n) >= nn || !(pts[static_cast<size_t>(n)][1] < kFreeTopY))
        throw ConvertError("ayanesheet: slit node is not a free node");
      if (member.count(n) || A_of.count(n)) throw ConvertError("ayanesheet: duplicate slit node");
    }
    member[a] = b;
    A_of[b] = a;
  }
  std::map<int, size_t> row_of;
  for (size_t i = 0; i < big.size(); ++i)
    for (int n : big[i]) row_of[n] = i;
  for (const auto& [a, b] : member) {
    if (row_of.at(a) != row_of.at(b)) throw ConvertError("ayanesheet: slit pair spans multiple rows");
  }

  std::vector<std::vector<int>> order_rows;
  order_rows.reserve(big.size());
  for (const auto& r : big) {
    std::vector<int> nodes;
    for (int n : r)
      if (!A_of.count(n)) nodes.push_back(n);
    std::sort(nodes.begin(), nodes.end(), [&](int a, int b) {
      const double aa = AzimuthWrap(pts[static_cast<size_t>(a)]);
      const double ab = AzimuthWrap(pts[static_cast<size_t>(b)]);
      if (aa != ab) return aa < ab;
      return a < b;
    });
    order_rows.push_back(std::move(nodes));
  }
  const size_t nr = order_rows.size();
  const size_t nc = order_rows[0].size();
  for (size_t i = 1; i < nr; ++i) {
    if (order_rows[i].size() != nc) throw ConvertError("ayanesheet: uneven strand rows");
  }

  ExtractedStrands out;
  out.node_pts = std::move(pts);
  out.rows.assign(nr, std::vector<Vec3>(nc));
  out.offs.assign(nr, std::vector<Vec3>(nc, Vec3{0.0, 0.0, 0.0}));
  out.ids.assign(nr, std::vector<std::array<int, 2>>(nc, {-1, -1}));
  for (size_t i = 0; i < nr; ++i) {
    for (size_t c = 0; c < nc; ++c) {
      const int n = order_rows[i][c];
      out.ids[i][c][0] = n;
      out.rows[i][c] = out.node_pts[static_cast<size_t>(n)];
      const auto mit = member.find(n);
      if (mit != member.end()) {
        out.ids[i][c][1] = mit->second;
        out.offs[i][c] = Sub(out.node_pts[static_cast<size_t>(mit->second)], out.node_pts[static_cast<size_t>(n)]);
      }
    }
  }
  if (!member.empty()) {
    std::set<size_t> slit_cols;
    for (size_t i = 0; i < nr; ++i) {
      int cnt = 0;
      for (size_t c = 0; c < nc; ++c) {
        if (out.ids[i][c][1] >= 0) {
          ++cnt;
          slit_cols.insert(c);
        }
      }
      if (cnt != 1) throw ConvertError("ayanesheet: slit pairs not one per row");
    }
    if (slit_cols.size() != 1) throw ConvertError("ayanesheet: slit pairs not in a single column");
    out.slit_col = static_cast<int>(*slit_cols.begin());
  }
  return out;
}

// --------------------------------------------------------------------------------------------------------- Step 3
// Row map, thigh span/start, select_under, thigh_tight, cover (ayane_sheet.py lines 287-885).

std::vector<double> NormHeights(const std::vector<std::vector<Vec3>>& rows, const std::vector<Vec3>& anchor) {
  const size_t nr = rows.size();
  const size_t nc = rows[0].size();
  std::vector<double> out(nr);
  for (size_t r = 0; r < nr; ++r) {
    std::vector<double> vals;
    vals.reserve(nc);
    for (size_t c = 0; c < nc; ++c) {
      const double v = (anchor[c][1] - rows[r][c][1]) / (anchor[c][1] - rows[nr - 1][c][1]);
      if (!std::isnan(v)) vals.push_back(v);
    }
    out[r] = num::NpMean1D(vals);
  }
  return out;
}

std::vector<size_t> ComputeRowMap(const std::vector<double>& our_h, const std::vector<double>& aya_h) {
  if (aya_h.size() < 2) throw ConvertError("ayanesheet: row_map needs at least two aya03 rows");
  for (double h : our_h)
    if (!std::isfinite(h)) throw ConvertError("ayanesheet: non-finite normalized row height");
  for (double a : aya_h)
    if (!std::isfinite(a)) throw ConvertError("ayanesheet: non-finite reference normalized row height");
  std::vector<size_t> out;
  out.reserve(our_h.size());
  for (double h : our_h) {
    std::vector<double> d(aya_h.size());
    std::vector<size_t> o(aya_h.size());
    for (size_t j = 0; j < aya_h.size(); ++j) {
      d[j] = std::fabs(h - aya_h[j]);
      o[j] = j;
    }
    std::sort(o.begin(), o.end(), [&](size_t a, size_t b) {
      if (d[a] != d[b]) return d[a] < d[b];
      return a < b;
    });
    const size_t j1 = o[0];
    const size_t j2 = o[1];
    out.push_back((std::fabs(d[j1] - d[j2]) < kRowTie) ? std::min(j1, j2) : j1);
  }
  for (size_t i = 0; i + 1 < out.size(); ++i) {
    if (out[i + 1] < out[i]) throw ConvertError("ayanesheet: row_map is not non-decreasing");
  }
  if (out.back() != aya_h.size() - 1) throw ConvertError("ayanesheet: row_map last row does not map to aya03 last");
  return out;
}

double ComputeThighV4(const core::Model& ref_model, const std::vector<sheet::Shape>& ref_shapes,
                      const core::Model& suit_model) {
  if (ref_shapes.size() < 4) throw ConvertError("ayanesheet: ref sheet has fewer than 4 shapes");
  auto pair_dists = [](const core::Model& m) {
    std::array<double, 2> d{};
    const int bs[2] = {6, 12};
    for (int i = 0; i < 2; ++i) d[i] = Norm1D(Sub(JointOf(m, bs[i] + 1), JointOf(m, bs[i])));
    return d;
  };
  const auto d_ref = pair_dists(ref_model);
  const auto d_ours = pair_dists(suit_model);
  const std::array<double, 2> far = {
      NpMax2(ref_shapes[kThighs[0][0]].params[4], ref_shapes[kThighs[0][0]].params[5]),
      NpMax2(ref_shapes[kThighs[1][0]].params[4], ref_shapes[kThighs[1][0]].params[5]),
  };
  const double scale = num::NpMean1D(d_ours) / num::NpMean1D(d_ref);
  const double far_mean = num::NpMean1D(far);
  const int bs[2] = {6, 12};
  std::array<double, 2> v4_sides{};
  for (int i = 0; i < 2; ++i) {
    const double dy = JointOf(suit_model, bs[i] + 1)[1] - JointOf(suit_model, bs[i])[1];
    const double uy = dy / d_ours[i];
    v4_sides[i] = far_mean * scale * uy;
  }
  return num::NpMean1D(v4_sides);
}

std::vector<sheet::Shape> MakeAyaneStart(const std::vector<sheet::Shape>& ref_shapes,
                                         const std::map<int, sheet::BoneFrame>& RF,
                                         const std::map<int, sheet::BoneFrame>& OF, double v4) {
  if (ref_shapes.size() < 4) throw ConvertError("ayanesheet: ref sheet has fewer than 4 shapes");
  std::vector<sheet::Shape> out(ref_shapes.begin(), ref_shapes.begin() + 2);
  struct ThInit {
    uint8_t bone;
    double x, z, r, hi;
  };
  std::array<ThInit, 2> th{};
  for (size_t ti = 0; ti < 2; ++ti) {
    const int k = kThighs[ti][0];
    const int bone = kThighs[ti][1];
    const auto& s = ref_shapes[static_cast<size_t>(k)];
    if (s.kind != 7) throw ConvertError("ayanesheet: ref thigh shape is not kind 7");
    const auto& rf = RequireFrame(RF, static_cast<int>(s.bone));
    const auto& of = RequireFrame(OF, bone);
    auto make_end = [&](double z) -> Vec3 {
      const double vec[3] = {s.params[0], s.params[1], z};
      Vec3 rot_v{};
      for (int r = 0; r < 3; ++r) rot_v[r] = num::NpDotFused(vec, rf.rot[r].data(), 3);
      return Sub(Add(rf.origin, rot_v), of.origin);
    };
    const Vec3 e0 = make_end(s.params[4]);
    const Vec3 e1 = make_end(s.params[5]);
    const Vec3 c{(e0[0] + e1[0]) / 2.0, (e0[1] + e1[1]) / 2.0, (e0[2] + e1[2]) / 2.0};
    th[ti] = ThInit{static_cast<uint8_t>(bone), c[0], c[2], (s.params[2] + s.params[3]) / 2.0, NpMax2(e0[1], e1[1])};
  }
  const std::array<double, 2> his = {th[0].hi, th[1].hi};
  const double hi = num::NpMean1D(his);
  for (size_t ti = 0; ti < 2; ++ti) {
    out.push_back(sheet::Shape{th[ti].bone, 2, {1.0, th[ti].x, th[ti].z, th[ti].r, v4, hi}});
  }
  return out;
}

std::vector<uint8_t> SelectUnder(const std::vector<std::vector<Vec3>>& rows, std::span<const Vec3> P) {
  const size_t nr = rows.size();
  const size_t nc = rows[0].size();
  std::vector<double> r0_az(nc), r0_y(nc), rh_az(nc), rh_y(nc);
  for (size_t c = 0; c < nc; ++c) {
    r0_az[c] = AzDeg(rows[0][c]);
    r0_y[c] = rows[0][c][1];
    rh_az[c] = AzDeg(rows[nr - 1][c]);
    rh_y[c] = rows[nr - 1][c][1];
  }
  std::vector<double> paz(P.size());
  for (size_t i = 0; i < P.size(); ++i) paz[i] = AzDeg(P[i]);
  const auto y0 = num::NpInterpPeriodic360(paz, r0_az, r0_y);
  const auto yh = num::NpInterpPeriodic360(paz, rh_az, rh_y);
  std::vector<uint8_t> mask(P.size(), 0);
  for (size_t i = 0; i < P.size(); ++i) {
    if (P[i][1] < y0[i] && P[i][1] >= yh[i]) mask[i] = 1;
  }
  return mask;
}

double NearestDistPoint(const Vec3& q, std::span<const Vec3> E) {
  bool any = false;
  double best = kInf();
  for (const auto& e : E) {
    const double d = NormRow3(Sub(q, e));
    best = any ? NpMin2(best, d) : d;
    any = true;
  }
  return best;
}

// --------------------------------------------------------------------------------------------------------- Step 4
// Fit 4 collision shapes (ayane_sheet.py fit_ayane / fit_shapes_ay / reset_inactive_ay / choose_start).

struct AyaneCtx {
  std::array<Vec3, 4> origins{};
  const std::vector<std::vector<Vec3>>& rows;
  const std::vector<Vec3>& edges;
  std::vector<std::array<double, 8>> target_f;
  std::vector<Vec3> cover_must;
  std::vector<Vec3> cover_want;
  std::vector<Vec3> cover_floor;
};

struct AyMargins {
  double node = 0.0;
  double mirror = 0.0;
  double floor = 0.0;
  double MinGated() const { return NpMin2(NpMin2(node, mirror), floor); }
  bool Feasible() const { return node >= 0.0 && mirror >= 0.0 && floor >= 0.0; }
};

AyMargins ComputeAyMargins(std::span<const sheet::Shape> shapes, const AyaneCtx& ctx) {
  AyMargins m;
  bool any_e = false;
  double emin = kInf();
  for (const auto& e : ctx.edges) {
    const double sd = FastPointStandoffId(shapes, ctx.origins, e);
    emin = any_e ? NpMin2(emin, sd) : sd;
    any_e = true;
  }
  m.node = emin - kNodeMargin;
  m.mirror = sheet::MirrorMargin(shapes[2], shapes[3]);
  if (ctx.cover_floor.empty()) {
    m.floor = kInf();
  } else {
    bool any_f = false;
    double fmax = -kInf();
    for (const auto& p : ctx.cover_floor) {
      const double sd = FastPointStandoffId(shapes, ctx.origins, p);
      fmax = any_f ? NpMax2(fmax, sd) : sd;
      any_f = true;
    }
    m.floor = -fmax - kGateSlack;
  }
  return m;
}

std::vector<sheet::Shape> ResetInactiveAy(const std::vector<sheet::Shape>& shapes,
                                          const std::vector<sheet::Shape>& start, const AyaneCtx& ctx) {
  const size_t nr = ctx.rows.size();
  const size_t nc = ctx.rows[0].size();
  std::vector<sheet::Shape> cur = shapes;
  for (int n_pass = 1; n_pass <= kResetPasses; ++n_pass) {
    std::set<size_t> near;
    for (size_t r = 0; r < nr; ++r) {
      for (size_t c = 0; c < nc; ++c) {
        const Vec3& p = ctx.rows[r][c];
        size_t best_k = 0;
        double best_d = sheet::ShapeSd(cur[0].kind, cur[0].params, Sub(p, ctx.origins[0]));
        for (size_t k = 1; k < cur.size(); ++k) {
          const double d = sheet::ShapeSd(cur[k].kind, cur[k].params, Sub(p, ctx.origins[k]));
          if (d < best_d) {
            best_d = d;
            best_k = k;
          }
        }
        near.insert(best_k);
      }
    }
    bool changed = false;
    for (size_t k = 0; k < cur.size(); ++k) {
      if (near.count(k) || k == 2 || k == 3) continue;
      for (int j : FreeParamsForKind(cur[k].kind)) {
        if (cur[k].params[static_cast<size_t>(j)] == start[k].params[static_cast<size_t>(j)]) continue;
        std::vector<sheet::Shape> trial = cur;
        trial[k].params[static_cast<size_t>(j)] = start[k].params[static_cast<size_t>(j)];
        if (ComputeAyMargins(trial, ctx).Feasible()) {
          cur = std::move(trial);
          changed = true;
        }
      }
    }
    if (!changed) return cur;
  }
  throw ConvertError("ayanesheet: reset_inactive_ay did not reach a fixed point");
}

int AtStartCount(const std::vector<sheet::Shape>& shapes, const std::vector<sheet::Shape>& start) {
  int cnt = 0;
  for (size_t k = 0; k < start.size(); ++k) {
    for (int j : FreeParamsForKind(start[k].kind)) {
      if (shapes[k].params[static_cast<size_t>(j)] == start[k].params[static_cast<size_t>(j)]) ++cnt;
    }
  }
  return cnt;
}

std::vector<sheet::Shape> FitShapes4(const std::vector<sheet::Shape>& start, const AyaneCtx& ctx, double d5_weight,
                                     double step_val) {
  const size_t nr = ctx.rows.size();
  const size_t nc = ctx.rows[0].size();
  std::vector<Vec3> P;
  std::vector<int> rid;
  std::vector<int> sec;
  P.reserve(nr * nc);
  rid.reserve(nr * nc);
  sec.reserve(nr * nc);
  for (size_t r = 0; r < nr; ++r) {
    for (size_t c = 0; c < nc; ++c) {
      const Vec3& p = ctx.rows[r][c];
      if (std::isnan(p[0]) || std::isnan(p[1]) || std::isnan(p[2])) continue;
      P.push_back(p);
      rid.push_back(static_cast<int>(r));
      sec.push_back(sheet::SectorIndex(AzDeg(p)));
    }
  }
  struct Cell {
    size_t r;
    size_t i;
    std::vector<size_t> idxs;
  };
  std::vector<Cell> cells;
  for (size_t r = 0; r < nr; ++r) {
    for (size_t i = 0; i < 8; ++i) {
      if (std::isnan(ctx.target_f[r][i])) continue;
      Cell cell{r, i, {}};
      for (size_t pi = 0; pi < P.size(); ++pi) {
        if (rid[pi] == static_cast<int>(r) && sec[pi] == static_cast<int>(i)) cell.idxs.push_back(pi);
      }
      if (!cell.idxs.empty()) cells.push_back(std::move(cell));
    }
  }

  // Slots: AY_THIGH_FREE = {2: (1,2,3,5), 3: (1,2,3,5)}, AY_THIGH_TIES = {(3,5): (2,5)}
  std::vector<std::pair<size_t, size_t>> slots;
  for (size_t k = 0; k < start.size(); ++k) {
    std::vector<int> fp = (k == 2 || k == 3) ? std::vector<int>{1, 2, 3, 5} : FreeParamsForKind(start[k].kind);
    for (int j : fp) {
      if (k == 3 && j == 5) continue;  // tied to (2, 5)
      slots.emplace_back(k, static_cast<size_t>(j));
    }
  }
  std::vector<double> x0(slots.size());
  for (size_t si = 0; si < slots.size(); ++si) x0[si] = start[slots[si].first].params[slots[si].second];

  auto build = [&](std::span<const double> x) {
    std::vector<sheet::Shape> out = start;
    for (size_t si = 0; si < slots.size(); ++si) out[slots[si].first].params[slots[si].second] = x[si];
    out[3].params[5] = out[2].params[5];
    return out;
  };

  std::vector<double> bound_sq(slots.size());
  std::vector<double> sd_P(P.size());
  std::vector<double> cell_buf;
  std::vector<double> diff(cells.size());
  std::vector<double> node_sq(ctx.edges.size());
  std::vector<double> must_sq(ctx.cover_must.size());
  std::vector<double> want_sq(ctx.cover_want.size());
  std::vector<double> floor_sq(ctx.cover_floor.size());

  auto cost = [&](std::span<const double> x) -> double {
    const auto shp = build(x);

    // 1. bound
    for (size_t i = 0; i < slots.size(); ++i) {
      const double over = Hinge0(std::fabs(x[i] - x0[i]) - kBound);
      bound_sq[i] = over * over;
    }
    double t_bound = num::NpSum1D(bound_sq) * 1e6;
    for (const auto& sh : shp) {
      const auto& v = sh.params;
      if (sh.kind == 4) {
        num::PySum s;
        for (size_t j = 3; j < 6; ++j) {
          const double d = Hinge0(0.01 - v[j]);
          s.Add(d * d);
        }
        t_bound += s.Result() * 1e4;
      } else if (sh.kind == 2) {
        const double d3 = Hinge0(0.01 - v[3]);
        const double d45 = Hinge0((v[4] + 0.01) - v[5]);
        t_bound += (d3 * d3) * 1e4 + (d45 * d45) * 1e4;
      } else if (sh.kind == 7) {
        const double d2 = Hinge0(0.01 - v[2]);
        const double d3 = Hinge0(0.01 - v[3]);
        const double d45 = Hinge0((v[4] + 0.01) - v[5]);
        t_bound += ((d2 * d2 + d3 * d3) + d45 * d45) * 1e4;
      }
    }

    // 2. sq & 3. d5
    for (size_t pi = 0; pi < P.size(); ++pi) sd_P[pi] = FastPointStandoffId(shp, ctx.origins, P[pi]);
    for (size_t ci = 0; ci < cells.size(); ++ci) {
      const auto& cell = cells[ci];
      cell_buf.clear();
      cell_buf.reserve(cell.idxs.size());
      for (size_t idx : cell.idxs) cell_buf.push_back(sd_P[idx]);
      diff[ci] = num::NpMedian1D(cell_buf) - ctx.target_f[cell.r][cell.i];
    }
    num::PySum sq_sum, d5_sum;
    for (double d : diff) {
      sq_sum.Add(d * d);
      const double h = Hinge0(std::fabs(d) - kD5Hinge);
      d5_sum.Add(h * h);
    }
    const double t_sq = sq_sum.Result();
    const double t_d5 = d5_sum.Result() * d5_weight;

    // 4. node
    const double node_thresh = kNodeMargin + kFitInset;
    for (size_t ei = 0; ei < ctx.edges.size(); ++ei) {
      const double sq = FastPointStandoffId(shp, ctx.origins, ctx.edges[ei]);
      const double v = Hinge0(node_thresh - sq);
      node_sq[ei] = v * v;
    }
    const double t_node = num::NpSum1D(node_sq) * 1e6;

    // 5. mirror ((2, 3),)
    num::PySum mir_sum;
    {
      const double d = Hinge0(kFitInset - sheet::MirrorMargin(shp[2], shp[3]));
      mir_sum.Add(d * d);
    }
    const double t_mirror = mir_sum.Result() * 1e6;

    // 6. clear (empty our_skin -> 0.0)
    const double t_clear = 0.0;

    // 7. cover (must)
    for (size_t i = 0; i < ctx.cover_must.size(); ++i) {
      const double sm = FastPointStandoffId(shp, ctx.origins, ctx.cover_must[i]);
      const double v = Hinge0(sm + kGateMargin);
      must_sq[i] = v * v;
    }
    const double t_cover = num::NpSum1D(must_sq) * kMustWeight;

    // 8. deep (want)
    double t_deep = 0.0;
    if (!ctx.cover_want.empty()) {
      for (size_t i = 0; i < ctx.cover_want.size(); ++i) {
        const double sw = FastPointStandoffId(shp, ctx.origins, ctx.cover_want[i]);
        const double v = Hinge0(sw + kGateMargin);
        want_sq[i] = v * v;
      }
      t_deep = num::NpSum1D(want_sq) * kTightWeight;
    }

    // Python sum(t.values()) in dict insertion order: bound, sq, d5, node, mirror, clear, cover, deep [, floor]
    num::PySum total;
    total.Add(t_bound);
    total.Add(t_sq);
    total.Add(t_d5);
    total.Add(t_node);
    total.Add(t_mirror);
    total.Add(t_clear);
    total.Add(t_cover);
    total.Add(t_deep);

    // 9. floor (added only when non-empty)
    if (!ctx.cover_floor.empty()) {
      for (size_t i = 0; i < ctx.cover_floor.size(); ++i) {
        const double sf = FastPointStandoffId(shp, ctx.origins, ctx.cover_floor[i]);
        const double v = Hinge0(sf + kFitInset);
        floor_sq[i] = v * v;
      }
      total.Add(num::NpSum1D(floor_sq) * 1e6);
    }
    return total.Result();
  };

  std::vector<double> x = x0;
  const std::vector<double> step(x0.size(), step_val);
  for (int r = 0; r < 4; ++r) {
    auto res = sheet::NelderMead(cost, x, step, 3000, 1e-14);
    x = std::move(res.x);
  }
  return build(x);
}

std::vector<sheet::Shape> FitAyane4Shapes(const core::Model& ref_model, const sheet::Kind2Sheet& ref,
                                          const std::vector<std::vector<Vec3>>& ref_rows,
                                          const std::map<int, sheet::BoneFrame>& RF, const core::Model& suit_model,
                                          const std::map<int, sheet::BoneFrame>& OF, const Vec3& H_ours,
                                          const ExtractedStrands& st, const sheet::G1ClothData& g1,
                                          const std::vector<Vec3>& edges, const std::vector<Vec3>& anchor) {
  const double v4 = ComputeThighV4(ref_model, ref.shapes, suit_model);
  const std::vector<sheet::Shape> start = MakeAyaneStart(ref.shapes, RF, OF, v4);

  const auto ref_anchor = sheet::DeriveClosed(ref_rows).anchor;
  const auto our_h = NormHeights(st.rows, anchor);
  const auto aya_h = NormHeights(ref_rows, ref_anchor);
  const auto rmap = ComputeRowMap(our_h, aya_h);

  const auto target_all = sheet::StandoffTable(ref.shapes, ref_rows, RF);
  AyaneCtx ctx{{}, st.rows, edges, {}, {}, {}, {}};
  for (size_t k = 0; k < 4; ++k) {
    const auto& bf = RequireFrame(OF, static_cast<int>(start[k].bone));
    if (!IsIdentityRot(bf.rot)) throw ConvertError("ayanesheet: expected identity bone frame in suit model");
    ctx.origins[k] = bf.origin;
  }
  ctx.target_f.resize(rmap.size());
  for (size_t r = 0; r < rmap.size(); ++r) {
    const size_t mr = rmap[r];
    if (mr >= target_all.size()) throw ConvertError("ayanesheet: ref sheet has too few rows for row_map");
    for (size_t i = 0; i < 8; ++i) {
      const double v = target_all[mr][i];
      ctx.target_f[r][i] = std::isnan(v) ? kNaN() : std::max(v, kNodeMargin);
    }
  }

  // Load UNDER pieces. On vay_sk_d c2/c4, object 3 merges skirt (mesh 1) and bikini (meshes 2..4) into decl 1 (2 decls total)
  // rather than placing bikini in decl 2 (3 decls total on c0). Keep (3, 2) exact when 3+ decls exist; extract meshes {2, 3, 4}
  // from decl 1 when obj 3 has 2 decls.
  std::map<std::pair<int, int>, std::vector<Vec3>> pieces;
  for (const auto& [o, d] : kUnder) {
    if (o == 3 && d == 2 && suit_model.geo.size() > 3 && suit_model.geo[3].decls.size() == 2) {
      const auto P31 = sheet::DeclPositions(suit_model, 3, 1, H_ours);
      static constexpr std::array<int, 3> kBikMeshes = {2, 3, 4};
      const auto m234 = MeshVertices(suit_model, 3, 1, kBikMeshes);
      std::vector<Vec3> bik;
      bik.reserve(m234.size());
      for (uint32_t v : m234) bik.push_back(P31[v]);
      pieces[{o, d}] = std::move(bik);
    } else {
      pieces[{o, d}] = sheet::DeclPositions(suit_model, o, d, H_ours);
    }
  }

  // Build G1 cloth triangles at node_pts for thigh_tight
  std::vector<std::array<Vec3, 3>> FC;
  FC.reserve(g1.faces.size());
  for (const auto& f : g1.faces) {
    FC.push_back({st.node_pts[static_cast<size_t>(f[0])], st.node_pts[static_cast<size_t>(f[1])],
                  st.node_pts[static_cast<size_t>(f[2])]});
  }

  // thigh_tight + cover must/want
  std::set<std::pair<int, size_t>> tight;
  for (int obj : kThighSkinObjs) {
    const auto& P = pieces.at({obj, 0});
    const auto sel = SelectUnder(st.rows, P);
    for (size_t i = 0; i < P.size(); ++i) {
      if (!sel[i]) continue;
      const double hmin = RayMinHit(P[i], FC);
      if (std::isnan(hmin)) continue;
      const double g = hmin - num::Hypot2(P[i][0], P[i][2]);
      if (g < kThighTight) tight.insert({obj, i});
    }
    for (size_t i = 0; i < P.size(); ++i) {
      if (!sel[i]) continue;
      if (NearestDistPoint(P[i], edges) > kEdgeD7) {
        if (tight.count({obj, i})) {
          ctx.cover_want.push_back(P[i]);
        } else {
          ctx.cover_must.push_back(P[i]);
        }
      }
    }
  }

  // cover floor
  for (const auto& key : kFloorPieces) {
    const auto& P = pieces.at(key);
    const auto sel = SelectUnder(st.rows, P);
    for (size_t i = 0; i < P.size(); ++i) {
      if (sel[i] && std::fabs(AzDeg(P[i])) < kFloorAz) ctx.cover_floor.push_back(P[i]);
    }
  }

  // Starts A (d5=10, step=0.01) and B (d5=1, step=0.02)
  struct Alt {
    std::vector<sheet::Shape> shapes;
    AyMargins mg;
  };
  const std::array<std::pair<double, double>, 2> kStarts = {{{10.0, 0.01}, {1.0, 0.02}}};
  std::array<Alt, 2> alts;
  for (size_t ai = 0; ai < 2; ++ai) {
    const auto fitted = FitShapes4(start, ctx, kStarts[ai].first, kStarts[ai].second);
    alts[ai].shapes = ResetInactiveAy(fitted, start, ctx);
    alts[ai].mg = ComputeAyMargins(alts[ai].shapes, ctx);
  }

  // choose_start (ruling D5c)
  const double m0 = alts[0].mg.MinGated();
  const double m1 = alts[1].mg.MinGated();
  const double top = std::isnan(m0) ? m1 : (std::isnan(m1) ? m0 : std::max(m0, m1));
  size_t best_idx = 0;
  int best_at_start = -1;
  bool any_tied = false;
  for (size_t ai = 0; ai < 2; ++ai) {
    if (top - alts[ai].mg.MinGated() <= kTieMargin) {
      const int cnt = AtStartCount(alts[ai].shapes, start);
      if (!any_tied || cnt > best_at_start) {
        best_idx = ai;
        best_at_start = cnt;
        any_tied = true;
      }
    }
  }
  if (!alts[best_idx].mg.Feasible()) throw ConvertError("ayanesheet: 4-shape fit is not feasible");
  return alts[best_idx].shapes;
}

// --------------------------------------------------------------------------------------------------------- Step 5
// Bind-derived 5th hip shape (gen_ayane_as1v2.py fit_hip_v2).

struct HipV2Result {
  sheet::Shape hip;
  std::vector<Vec3> e_bind;
  std::vector<Vec3> na_bind;
  std::vector<Vec3> TP;
  std::vector<Vec3> TP_deep;
  std::vector<Vec3> U;
};

struct HipTerms {
  double tmax = 0.0;
  double emin = 0.0;
  double reach = 0.0;
  double spread = 0.0;
  double front = -kInf();
};

std::vector<Vec3> BuildHipUnitSphere() {
  const auto th_all = num::NpLinspace(0.0, kPi, 25);
  const auto ph_all = num::NpLinspace(-kPi, kPi, 49);
  std::vector<Vec3> U;
  U.reserve(23 * 48 + 2);
  for (size_t ai = 1; ai + 1 < th_all.size(); ++ai) {
    const double sa = num::Sin(th_all[ai]);
    const double ca = num::Cos(th_all[ai]);
    for (size_t bi = 0; bi + 1 < ph_all.size(); ++bi) {
      U.push_back(Vec3{sa * num::Cos(ph_all[bi]), ca, sa * num::Sin(ph_all[bi])});
    }
  }
  U.push_back(Vec3{0.0, 1.0, 0.0});
  U.push_back(Vec3{0.0, -1.0, 0.0});
  return U;
}

HipTerms EvalHipTerms(std::span<const sheet::Shape> four, std::span<const Vec3> origins4, const Vec3& hip_origin,
                      const sheet::Shape& s, std::span<const Vec3> TP, std::span<const double> four_tp,
                      std::span<const Vec3> e_bind, std::span<const Vec3> na_bind, std::span<const Vec3> U,
                      std::vector<double>& pos_o) {
  HipTerms d;
  double tmax = -kInf();
  for (size_t i = 0; i < TP.size(); ++i) {
    const double sd5 = sheet::ShapeSd(4, s.params, Sub(TP[i], hip_origin));
    const double v = NpMin2(four_tp[i], sd5);
    tmax = (i == 0) ? v : NpMax2(tmax, v);
  }
  d.tmax = tmax;

  double e_edge = kInf();
  for (size_t i = 0; i < e_bind.size(); ++i) {
    const double sd = sheet::ShapeSd(4, s.params, Sub(e_bind[i], hip_origin));
    e_edge = (i == 0) ? sd : NpMin2(e_edge, sd);
  }
  double e_na = kInf();
  for (size_t i = 0; i < na_bind.size(); ++i) {
    const double sd = sheet::ShapeSd(4, s.params, Sub(na_bind[i], hip_origin));
    e_na = (i == 0) ? sd : NpMin2(e_na, sd);
  }
  d.emin = NpMin2(e_edge, e_na);

  double reach = -kInf();
  bool has_front = false;
  double front = -kInf();
  for (size_t i = 0; i < U.size(); ++i) {
    const Vec3 surf{s.params[0] + U[i][0] * s.params[3], s.params[1] + U[i][1] * s.params[4],
                    s.params[2] + U[i][2] * s.params[5]};
    const double oi = FastPointStandoffId(four, origins4, surf);
    reach = (i == 0) ? oi : NpMax2(reach, oi);
    pos_o[i] = Hinge0(oi);
    const int sec = sheet::SectorIndex(AzDeg(surf));
    if (sec == 0 || sec == 1 || sec == 7) {
      front = has_front ? NpMax2(front, oi) : oi;
      has_front = true;
    }
  }
  d.reach = reach;
  d.spread = num::NpMean1D(pos_o);
  d.front = front;
  return d;
}

HipV2Result FitHipV2(const std::vector<sheet::Shape>& four, const core::Model& suit_model,
                     const std::map<int, sheet::BoneFrame>& OF, const Vec3& H_ours, const sheet::Kind2Sheet& ref,
                     const ExtractedStrands& st, const sheet::DerivedGeometry& dus) {
  constexpr double kNeedDeep = 0.008;
  constexpr double kDeepInset = 0.00005;
  constexpr double kNeedAll = 0.005;
  constexpr double kNeedE = 0.0010;
  constexpr double kEInset = 0.00005;
  constexpr double kHard = 1e4;
  static constexpr std::array<double, 5> kHipStep = {0.01, 0.01, 0.02, 0.01, 0.01};
  static constexpr std::array<std::array<double, 5>, 3> kHipStarts = {{
      {-0.04, -0.09, 0.12, 0.08, 0.05},   // centred
      {-0.04, -0.08, 0.13, 0.09, 0.06},   // wide
      {-0.05, -0.08, 0.12, 0.09, 0.065},  // deep
  }};

  const size_t nrow = st.rows.size();
  const size_t cols = st.rows[0].size();

  // Construct temporary 4-shape sheet to simulate DOA4 bind skirt
  sheet::Kind2Sheet s_tmp;
  s_tmp.ring = ref.ring;
  s_tmp.axis = ref.axis;
  s_tmp.bone = static_cast<uint8_t>(kSheetBone);
  s_tmp.b3 = ref.b3;
  s_tmp.obj = static_cast<uint16_t>(kSheetObj);
  s_tmp.cols = static_cast<uint8_t>(cols);
  s_tmp.segs = static_cast<uint8_t>(nrow + kSpareRows);
  s_tmp.split = ref.split;
  s_tmp.raw9_11 = ref.raw9_11;
  s_tmp.flags = ref.flags;
  s_tmp.coeff = ref.coeff;
  s_tmp.lateral = dus.lateral;
  for (size_t sr = 0; sr < kSpareRows; ++sr) s_tmp.lateral.push_back(dus.lateral.back());
  s_tmp.segment = dus.segment;
  s_tmp.angle.assign(cols, -1);
  s_tmp.anchor = dus.anchor;
  s_tmp.shapes = four;

  const auto bind = sheet::SheetBindPoints(suit_model, s_tmp);  // (segs+1, cols)
  std::vector<std::vector<Vec3>> bind_rows(bind.begin() + 1, bind.begin() + static_cast<std::ptrdiff_t>(1 + nrow));
  std::vector<Vec3> e_bind = sheet::EdgePoints(bind_rows, bind[0]);
  std::vector<Vec3> na_bind;
  na_bind.reserve((1 + nrow) * cols);
  for (size_t r = 0; r < 1 + nrow; ++r) {
    for (size_t c = 0; c < cols; ++c) na_bind.push_back(bind[r][c]);
  }

  // Target hip/underwear points from bind mesh
  const int bik_decl = (suit_model.geo.size() > 3 && suit_model.geo[3].decls.size() == 2) ? 1 : 2;
  const auto P30 = sheet::DeclPositions(suit_model, 3, 0, H_ours);
  const auto P32 = sheet::DeclPositions(suit_model, 3, bik_decl, H_ours);
  static constexpr std::array<int, 2> kHipMeshes = {3, 4};
  const auto m34 = MeshVertices(suit_model, 3, bik_decl, kHipMeshes);
  std::vector<Vec3> P_hip;
  P_hip.reserve(P30.size() + m34.size());
  P_hip.insert(P_hip.end(), P30.begin(), P30.end());
  for (uint32_t v : m34) P_hip.push_back(P32[v]);

  std::vector<Vec3> TP;
  std::vector<Vec3> TP_deep;
  for (const auto& p : P_hip) {
    if (p[1] < 0.003 && p[1] > -0.18 && std::fabs(AzDeg(p)) >= 65.0) {
      TP.push_back(p);
      if (p[1] < -0.015) TP_deep.push_back(p);
    }
  }
  if (TP.empty() || TP_deep.empty()) throw ConvertError("ayanesheet: FitHipV2 empty target set");

  std::array<Vec3, 4> origins4{};
  for (size_t k = 0; k < 4; ++k) {
    const auto& bf = RequireFrame(OF, static_cast<int>(four[k].bone));
    if (!IsIdentityRot(bf.rot)) throw ConvertError("ayanesheet: expected identity bone frame in FitHipV2");
    origins4[k] = bf.origin;
  }
  const auto& hip_bf = RequireFrame(OF, kSheetBone);
  if (!IsIdentityRot(hip_bf.rot)) throw ConvertError("ayanesheet: expected identity sheet bone frame in FitHipV2");
  const Vec3 hip_origin = hip_bf.origin;

  std::vector<double> four_tp(TP.size());
  for (size_t i = 0; i < TP.size(); ++i) four_tp[i] = FastPointStandoffId(four, origins4, TP[i]);
  std::vector<double> four_tp_deep(TP_deep.size());
  for (size_t i = 0; i < TP_deep.size(); ++i) four_tp_deep[i] = FastPointStandoffId(four, origins4, TP_deep[i]);

  std::vector<Vec3> U = BuildHipUnitSphere();
  std::vector<double> pos_o(U.size());

  auto mk = [](std::span<const double> x) -> sheet::Shape {
    auto axis_r = [](double v) { return NpMax2(1e-4, std::fabs(v)); };
    return sheet::Shape{static_cast<uint8_t>(kSheetBone), 4,
                        {0.0, x[0], x[1], axis_r(x[2]), axis_r(x[3]), axis_r(x[4])}};
  };

  auto eval_dp_max = [&](const sheet::Shape& s) -> double {
    double mx = -kInf();
    for (size_t i = 0; i < TP_deep.size(); ++i) {
      const double sd5 = sheet::ShapeSd(4, s.params, Sub(TP_deep[i], hip_origin));
      const double v = NpMin2(four_tp_deep[i], sd5);
      mx = (i == 0) ? v : NpMax2(mx, v);
    }
    return mx;
  };

  auto cost = [&](std::span<const double> x) -> double {
    const sheet::Shape s = mk(x);
    const HipTerms d = EvalHipTerms(four, origins4, hip_origin, s, TP, four_tp, e_bind, na_bind, U, pos_o);
    const double dp_max = eval_dp_max(s);
    double c = Hinge0(d.reach) + 0.5 * d.spread;
    c += kHard * Hinge0((dp_max + kNeedDeep) + kDeepInset);
    c += 50.0 * Hinge0(d.tmax + kNeedAll);
    c += kHard * Hinge0((kNeedE + kEInset) - d.emin);
    c += kHard * Hinge0(d.front);
    return c;
  };

  bool has_best = false;
  double best_reach = kInf();
  sheet::Shape best_shape{};
  for (const auto& x0_arr : kHipStarts) {
    std::vector<double> x(x0_arr.begin(), x0_arr.end());
    for (int pass = 0; pass < 3; ++pass) {
      auto res = sheet::NelderMead(cost, x, kHipStep, 3000, 1e-14);
      x = std::move(res.x);
    }
    const sheet::Shape s = mk(x);
    const HipTerms d = EvalHipTerms(four, origins4, hip_origin, s, TP, four_tp, e_bind, na_bind, U, pos_o);
    const double dp_max = eval_dp_max(s);
    const bool ok = (d.tmax < 0.0) && (dp_max <= -kNeedDeep + 1e-4) && (d.emin >= kNeedE) && (d.front <= 0.0) &&
                    std::isfinite(d.reach);
    if (ok && (!has_best || d.reach < best_reach)) {
      has_best = true;
      best_reach = d.reach;
      best_shape = s;
    }
  }
  if (!has_best) throw ConvertError("ayanesheet: fit_hip_v2 found no feasible start");

  return HipV2Result{best_shape, std::move(e_bind), std::move(na_bind), std::move(TP), std::move(TP_deep),
                     std::move(U)};
}

}  // namespace

void Apply(std::span<const uint8_t> tpr_bytes, core::Bytes* cat_bytes, std::span<const uint8_t> ref_tpr,
           std::span<const uint8_t> ref_cat) {
  if (!cat_bytes) throw ConvertError("ayanesheet::Apply: null cat_bytes");

  // 1. Decode aya03 (ref_cat entry 0) and validate (ring, axis, flags) + suit G1 MULTI_CLOTH header/object ID
  const sheet::Kind2Sheet ref = sheet::DecodeSheet(ref_cat, 0);
  if (ref.ring != 0) throw ConvertError("ayanesheet::Apply: reference sheet has open rows");
  if (ref.axis > 2) throw ConvertError("ayanesheet::Apply: reference sheet axis out of range");
  if (ref.shapes.size() < 4 || ref.shapes[2].kind != 7 || ref.shapes[3].kind != 7)
    throw ConvertError("ayanesheet::Apply: reference sheet missing expected 4 shapes (kind-7 thighs)");

  const sheet::G1ClothData g1 = sheet::ReadG1Cloth(*cat_bytes);
  if (g1.obj_id != kSheetObj) throw ConvertError("ayanesheet::Apply: G1 GRID_WRITE object != 3");

  // Load models & frames
  const auto ref_cat_sp = std::make_shared<const core::Bytes>(ref_cat.begin(), ref_cat.end());
  const auto suit_cat_sp = std::make_shared<const core::Bytes>(cat_bytes->begin(), cat_bytes->end());
  const core::Model ref_model = core::LoadModel("aya_ref", ref_tpr, ref_cat_sp);
  const core::Model suit_model = core::LoadModel("aya_suit", tpr_bytes, suit_cat_sp);

  const Vec3 H_ref = JointOf(ref_model, kSheetBone);
  const Vec3 H_ours = JointOf(suit_model, kSheetBone);
  const auto RF = sheet::SheetFrames(ref_model, kSheetBone, /*add_virtual_thighs=*/true);
  const auto OF = sheet::SheetFrames(suit_model, kSheetBone, /*add_virtual_thighs=*/false);
  const auto ref_rows = sheet::SheetMeshRows(ref_model, ref, H_ref);

  // 2. Extract 6x18 strands from G1 MULTI_CLOTH on obj 3 decl 1 (stride 60)
  uint32_t stride = 0;
  const std::vector<Vec3> P_decl1 = sheet::DeclPositions(suit_model, kSheetObj, kMapDecl, H_ours, &stride);
  if (stride != kMapStride) throw ConvertError("ayanesheet::Apply: object 3 decl 1 stride != 60");

  const ExtractedStrands st = ExtractStrands(g1, P_decl1);
  const size_t nrow = st.rows.size();
  const size_t cols = st.rows[0].size();
  const sheet::DerivedGeometry dus = sheet::DeriveClosed(st.rows);
  for (double v : dus.lateral)
    if (std::isnan(v)) throw ConvertError("ayanesheet::Apply: NaN derived lateral");
  for (double v : dus.segment)
    if (std::isnan(v)) throw ConvertError("ayanesheet::Apply: NaN derived segment");
  for (const auto& a : dus.anchor)
    if (std::isnan(a[0]) || std::isnan(a[1]) || std::isnan(a[2]))
      throw ConvertError("ayanesheet::Apply: NaN derived anchor");
  const std::vector<Vec3> edges = sheet::EdgePoints(st.rows, dus.anchor);

  // 3 & 4. Fit 4 shapes
  const std::vector<sheet::Shape> four =
      FitAyane4Shapes(ref_model, ref, ref_rows, RF, suit_model, OF, H_ours, st, g1, edges, dus.anchor);

  // 5. Fit bind-derived 5th hip shape (as1_v2) and quantize all 5 shapes to float32
  const HipV2Result hv2 = FitHipV2(four, suit_model, OF, H_ours, ref, st, dus);
  std::vector<sheet::Shape> f32;
  f32.reserve(5);
  for (const auto& sh : four) f32.push_back(sh);
  f32.push_back(hv2.hip);
  for (auto& sh : f32) {
    for (size_t j = 0; j < 6; ++j) sh.params[j] = static_cast<double>(num::PackF32(sh.params[j]));
  }

  // 6. Encode kind-2 sheet (purely derived laterals, aya03 coeffs & header fields, 1 spare row)
  const size_t segs = nrow + kSpareRows;
  sheet::Kind2Sheet s;
  s.ring = ref.ring;
  s.axis = ref.axis;
  s.bone = static_cast<uint8_t>(kSheetBone);
  s.b3 = ref.b3;
  s.obj = static_cast<uint16_t>(g1.obj_id);
  s.cols = static_cast<uint8_t>(cols);
  s.segs = static_cast<uint8_t>(segs);
  s.split = ref.split;
  s.raw9_11 = ref.raw9_11;
  s.flags = ref.flags;
  s.coeff = ref.coeff;
  s.end_entry_8b = ref.end_entry_8b;
  s.lateral = dus.lateral;
  for (size_t sr = 0; sr < kSpareRows; ++sr) s.lateral.push_back(dus.lateral.back());
  s.segment = dus.segment;
  s.angle.assign(cols, -1);
  s.anchor = dus.anchor;
  s.shapes = std::move(f32);

  // Column-major offset groups (126 groups, 114 members) + vertex map words (563 words) + V5 mesh check
  std::set<int> used;
  s.offsets.reserve(cols * segs);
  for (size_t c = 0; c < cols; ++c) {
    for (size_t r = 0; r < segs; ++r) {
      if (r >= nrow) {
        s.offsets.emplace_back();  // spare row: terminator only
        continue;
      }
      std::vector<Vec3> grp;
      grp.reserve(2);
      for (int k = 0; k < 2; ++k) {
        const int node = st.ids[r][c][static_cast<size_t>(k)];
        if (k == 1 && node == -1) continue;
        if (node < 0) throw ConvertError("ayanesheet::Apply: missing strand node id");
        const Vec3 q = (k == 0) ? st.rows[r][c] : Add(st.rows[r][c], st.offs[r][c]);
        std::vector<uint32_t> vs;
        for (const auto& [dk, byte_off] : g1.writes[static_cast<size_t>(node)]) {
          if (dk != kMapDecl || byte_off < 0 || (static_cast<uint32_t>(byte_off) % kMapStride) != 0u)
            throw ConvertError("ayanesheet::Apply: G1 write not a decl-1 vertex");
          vs.push_back(static_cast<uint32_t>(byte_off) / kMapStride);
        }
        std::sort(vs.begin(), vs.end());
        if (vs.empty()) throw ConvertError("ayanesheet::Apply: G1 node writes no vertex (V4)");

        double spread = 0.0;
        double dist = 0.0;
        for (uint32_t vi : vs) {
          if (vi >= P_decl1.size()) throw ConvertError("ayanesheet::Apply: vertex index OOB");
          spread = NpMax2(spread, NormRow3(Sub(P_decl1[vi], P_decl1[vs[0]])));
          dist = NpMax2(dist, NormRow3(Sub(P_decl1[vi], q)));
        }
        if (!(spread <= kV5Tol) || !(dist <= kV5Tol)) throw ConvertError("ayanesheet::Apply: V5 mesh check failed");
        if (!used.insert(node).second) throw ConvertError("ayanesheet::Apply: duplicate G1 node member");

        grp.push_back((k == 0) ? Vec3{0.0, 0.0, 0.0} : st.offs[r][c]);
        for (size_t i = 0; i < vs.size(); ++i) {
          const uint32_t w =
              (static_cast<uint32_t>(kMapDecl) << 24) | (vs[i] * kMapStride) | (i + 1 < vs.size() ? 1u : 0u);
          s.map_words.push_back(w);
        }
      }
      s.offsets.push_back(std::move(grp));
    }
  }

  core::Bytes cat_out = *cat_bytes;
  sheet::PatchCatWithSheet(&cat_out, s);

  const sheet::Kind2Sheet dec = sheet::DecodeSheet(cat_out, 0);
  if (dec.map_words != s.map_words) throw ConvertError("ayanesheet::Apply: written kind-2 sheet round-trip mismatch");
  if (dec.shapes.size() != 5) throw ConvertError("ayanesheet::Apply: decoded sheet shape count != 5");

  // Final float32 geometric gates (gen_ayane_as1v2.py lines 154-166)
  std::array<Vec3, 5> dec_origins{};
  for (size_t k = 0; k < 5; ++k) dec_origins[k] = RequireFrame(OF, static_cast<int>(dec.shapes[k].bone)).origin;
  const int bik_decl = (suit_model.geo.size() > 3 && suit_model.geo[3].decls.size() == 2) ? 1 : 2;
  const auto P32 = sheet::DeclPositions(suit_model, 3, bik_decl, H_ours);
  static constexpr std::array<int, 1> kMesh3 = {3};
  const auto m3 = MeshVertices(suit_model, 3, bik_decl, kMesh3);
  double q3_max = -kInf();
  bool any_q3 = false;
  for (uint32_t v : m3) {
    if (P32[v][1] < -0.010) {
      const double sd = FastPointStandoffId(dec.shapes, dec_origins, P32[v]);
      q3_max = any_q3 ? NpMax2(q3_max, sd) : sd;
      any_q3 = true;
    }
  }
  double dp_dec = -kInf();
  for (size_t i = 0; i < hv2.TP_deep.size(); ++i) {
    const double sd = FastPointStandoffId(dec.shapes, dec_origins, hv2.TP_deep[i]);
    dp_dec = (i == 0) ? sd : NpMax2(dp_dec, sd);
  }
  std::vector<double> dec_four_tp(hv2.TP.size());
  const std::span<const sheet::Shape> dec_four(dec.shapes.data(), 4);
  const std::span<const Vec3> dec_origins4(dec_origins.data(), 4);
  for (size_t i = 0; i < hv2.TP.size(); ++i) dec_four_tp[i] = FastPointStandoffId(dec_four, dec_origins4, hv2.TP[i]);
  std::vector<double> pos_o(hv2.U.size());
  const HipTerms d_dec = EvalHipTerms(dec_four, dec_origins4, dec_origins[4], dec.shapes[4], hv2.TP, dec_four_tp,
                                      hv2.e_bind, hv2.na_bind, hv2.U, pos_o);
  if (!any_q3 || !(q3_max <= -0.008)) throw ConvertError("ayanesheet::Apply: float32 Q3(y < -10mm) gate failed");
  if (!(dp_dec <= -0.008)) throw ConvertError("ayanesheet::Apply: float32 TP_deep gate failed");
  if (!(d_dec.emin >= 0.0010)) throw ConvertError("ayanesheet::Apply: float32 emin gate failed");
  if (!(d_dec.front <= 0.0)) throw ConvertError("ayanesheet::Apply: float32 front gate failed");

  *cat_bytes = std::move(cat_out);
}

}  // namespace doa4::suitconv::ayanesheet
